// Runs espleak's real sensor_update lambda (lambda.inc) against a rotating-dipole model.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <algorithm>
#include <functional>
#include <string>
using std::min; using std::max;

static bool verbose = false;
#define ESP_LOGW(tag, ...) do { if (verbose) { printf("W %s: ", tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define ESP_LOGD(tag, ...) do { if (verbose || getenv("T")) { printf("%.1f ", now_ms / 1000.0); printf("D %s: ", tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
struct Bin { bool state = false; int ons = 0; void publish_state(bool b) { if (b && !state) ons++; state = b; } };
struct Txt { void publish_state(const char *) {} };
struct Rate { float state = 200; };
long g_errors, g_quarter_rotations_total, g_quarter_rotations_flow;
int g_samples;
float g_qcal[10], g_disarm_s;
Bin g_sensor_failure, g_leak_warning, g_leak_detected;
Txt g_leak_trigger;
Rate g_sensor_sample_rate;
#define id(x) g_##x
static uint32_t now_ms;
uint32_t millis() { return now_ms; }

void sensor_update(float x, float y, float z) {
#include "lambda.inc"
}

// ---- model ----
struct Model {
  std::mt19937 rng;
  double R[3][3];       // sensor orientation
  double pos[3];        // sensor position relative to the magnet (m)
  double off[3] = {20, -10, 40};
  double scale;         // so the peak in-plane amplitude is ~amp uT
  double sigma = 0.5;
  double clock = 1.0;   // sensor clock error
  double jitter_ms = 0.3;
  double drift[3] = {0, 0, 0};  // uT/s offset drift
  double drift_t0 = 0;
  double t = 0, theta = 0;      // s, magnetic cycles
  double next_conv = 0;         // next conversion time
  float held[3] = {0, 0, 0};
  std::normal_distribution<double> N{0, 1};
  Model(int seed, double amp, int orient) : rng(seed) {
    std::uniform_real_distribution<double> U(-1, 1);
    // random rotation via random unit quaternion (orientation seed)
    std::mt19937 r2(1000 + orient);
    std::normal_distribution<double> n2(0, 1);
    double a = n2(r2), b = n2(r2), c = n2(r2), d = n2(r2), q = sqrt(a*a + b*b + c*c + d*d);
    a /= q; b /= q; c /= q; d /= q;
    double M[3][3] = {{a*a+b*b-c*c-d*d, 2*(b*c-a*d), 2*(b*d+a*c)},
                      {2*(b*c+a*d), a*a-b*b+c*c-d*d, 2*(c*d-a*b)},
                      {2*(b*d-a*c), 2*(c*d+a*b), a*a-b*b-c*c+d*d}};
    memcpy(R, M, sizeof R);
    // sensor beside the meter: random azimuth and height, 3-5 cm away
    double az = (orient % 7) * 0.9, h = ((orient % 5) - 2) * 0.01, rho = 0.03 + (orient % 3) * 0.01;
    pos[0] = rho * cos(az); pos[1] = rho * sin(az); pos[2] = h;
    scale = 1;
    double mx = 0;
    for (int i = 0; i < 360; i++) { double f[3]; field(i / 360.0, f); for (int k = 0; k < 3; k++) mx = max(mx, fabs(f[k])); }
    scale = amp / mx;
    for (int k = 0; k < 3; k++) held[k] = 0;
  }
  void field(double th, double *out) {  // dipole moment rotating in the xy plane
    double m[3] = {cos(2 * M_PI * th), sin(2 * M_PI * th), 0};
    double r = sqrt(pos[0]*pos[0] + pos[1]*pos[1] + pos[2]*pos[2]);
    double rh[3] = {pos[0] / r, pos[1] / r, pos[2] / r};
    double md = m[0]*rh[0] + m[1]*rh[1] + m[2]*rh[2];
    double B[3];
    for (int k = 0; k < 3; k++) B[k] = (3 * rh[k] * md - m[k]) / (r * r * r) * 1e-6 * scale;
    for (int i = 0; i < 3; i++) out[i] = R[i][0]*B[0] + R[i][1]*B[1] + R[i][2]*B[2];
  }
  // advance to time t1 with rotation rate f(t) cycles/s, polling every 5ms
  long polls = 0;
  void run(double dur, const std::function<double(double)> &rate) {
    double end = t + dur;
    const double dt = 0.0001;
    double next_poll = t;
    while (t < end) {
      theta += rate(t) * dt;
      t += dt;
      if (t >= next_conv) {  // sensor conversion completes; latest data held
        double f[3];
        field(theta, f);
        for (int k = 0; k < 3; k++) {
          double v = f[k] + off[k] + drift[k] * (t - drift_t0) + sigma * N(rng);
          v = std::clamp(v, -200.0, 200.0);
          held[k] = round(v / 0.00833) * 0.00833;
        }
        next_conv += 0.005 * clock;
      }
      if (t >= next_poll) {
        now_ms = (uint32_t)(t * 1000);
        sensor_update(held[0], held[1], held[2]);
        polls++;
        std::normal_distribution<double> J(0, jitter_ms / 1000);
        next_poll += 0.005 + J(rng);
      }
    }
  }
};

static double calibrated() { return g_qcal[9]; }

int main(int argc, char **argv) {
  std::string test = argv[1];
  int seed = atoi(argv[2]), orient = atoi(argv[3]);
  double amp = argc > 4 ? atof(argv[4]) : 30, sig = argc > 5 ? atof(argv[5]) : 0.5;
  verbose = getenv("V");
  Model m(seed, amp, orient);
  m.sigma = sig;
  std::uniform_real_distribution<double> U(-0.02, 0.02);
  m.clock = 1 + U(m.rng);
  // cold calibration: 15 s still, then flow at 1 cycle/s until calibrated
  m.run(60, [](double) { return 0.0; });
  double t0 = m.t;
  while (!calibrated() && m.t - t0 < 600) m.run(1, [](double) { return 1.0; });
  double caltime = m.t - t0;
  if (!calibrated()) { printf("%s seed=%d orient=%d CAL_FAIL failure=%d\n", test.c_str(), seed, orient, g_sensor_failure.state); return 0; }
  m.run(3, [](double) { return 0.0; });
  auto reset = [&]() { g_quarter_rotations_total = 0; g_errors = 0; g_leak_detected = Bin(); };
  // direction sign: forward 10 cycles
  reset(); m.run(10, [](double) { return 1.0; });
  int sign = g_quarter_rotations_total > 0 ? 1 : -1;
  printf("%s seed=%d orient=%d caltime=%.0fs sign=%+d ", test.c_str(), seed, orient, caltime, sign);
  if (test == "rate") {
    for (double r = 5; r <= 80; r += (r < 40 ? 5 : 2)) {
      reset(); m.run(1000 / r, [r](double) { return r; }); m.run(1, [](double) { return 0.0; });
      long err = sign * g_quarter_rotations_total - 4000;
      printf("%g:%ld%s ", r, err, g_leak_detected.ons ? "B" : "");
    }
  } else if (test == "backfwd") {
    reset(); m.run(100, [](double) { return 1.0; }); m.run(50.5 / 3, [](double) { return -3.0; }); m.run(1, [](double) { return 0.0; });
    printf("net_err=%ld", sign * g_quarter_rotations_total - 198);
  } else if (test == "osc") {
    for (double deg : {5.0, 20.0, 45.0, 90.0}) {
      reset(); double base = m.theta; double a = deg / 360;
      m.run(600, [&](double t) { return a * 2 * M_PI * 1.0 * cos(2 * M_PI * 1.0 * t); });
      printf("osc%g:net=%ld ", deg, g_quarter_rotations_total);
      (void)base;
    }
  } else if (test == "still") {
    long worst = 0;
    for (int p = 0; p < 72; p++) {
      m.run(1.0 / 72 / 0.5, [](double) { return 0.5; });
      reset(); m.run(600 / 72.0 * 4, [](double) { return 0.0; });
      worst = max(worst, labs(g_quarter_rotations_total));
    }
    printf("worst_net=%ld", worst);
  } else if (test == "leak") {
    reset(); double s0 = m.t;
    while (g_quarter_rotations_total == 0 && m.t - s0 < 600) m.run(1, [](double) { return 0.01; });
    printf("first_step=%.0fs", m.t - s0);
  } else if (test == "drift") {
    // offset drifts by k x amplitude over ~1000 cycles at 2 cycles/s, in a random direction
    for (double k : {0.5, 1.0, 2.0, 4.0}) {
      std::normal_distribution<double> N(0, 1);
      double d[3] = {N(m.rng), N(m.rng), N(m.rng)}, n = sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
      reset();
      m.drift_t0 = m.t;
      for (int i = 0; i < 3; i++) m.drift[i] = d[i] / n * k * amp / 500;
      m.run(500, [](double) { return 2.0; });
      for (int i = 0; i < 3; i++) { m.off[i] += m.drift[i] * (m.t - m.drift_t0); m.drift[i] = 0; }
      m.run(1, [](double) { return 0.0; });
      printf("k%g:err=%ld ", k, sign * g_quarter_rotations_total - 4000);
    }
  } else if (test == "stilldrift") {
    // offset shifts by 0.5 x amplitude while stopped, then flow 1000 cycles
    std::normal_distribution<double> N(0, 1);
    double d[3] = {N(m.rng), N(m.rng), N(m.rng)}, n = sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    for (double k : {0.25, 0.5}) {
      for (int i = 0; i < 3; i++) m.off[i] += d[i] / n * k * amp;
      reset(); m.run(500, [](double) { return 2.0; }); m.run(1, [](double) { return 0.0; });
      printf("k%g:err=%ld ", k, sign * g_quarter_rotations_total - 4000);
      for (int i = 0; i < 3; i++) m.off[i] -= d[i] / n * k * amp;
    }
  } else if (test == "recal") {
    for (int i = 0; i < 10; i++) g_qcal[i] = 0;
    m.run(60, [](double) { return 0.0; });
    double s0 = m.t;
    while (!calibrated() && m.t - s0 < 600) m.run(1, [](double) { return 3.0; });
    reset(); m.run(10, [](double) { return 1.0; });
    printf("sign2=%s", !calibrated() ? "CAL_FAIL" : g_quarter_rotations_total > 0 ? "+1" : "-1");
  } else if (test == "burst") {
    for (double r : {20.0, 30.0, 40.0, 55.0, 70.0, 100.0}) {
      reset(); double s0 = m.t;
      m.run(4, [=](double t) { return min(r, r * (t - s0) / 2); }); m.run(2, [](double) { return 0.0; });
      printf("%g:%s ", r, g_leak_detected.ons ? "ALARM" : "-");
    }
  }
  printf(" errors=%ld\n", g_errors);
}
