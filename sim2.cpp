// Two-sensor simulator: runs espleak's real sensor_update, sensor_fault and flow (sensor_flow) lambdas, extracted into
// sensor_update.inc, sensor_fault.inc and sensor_flow.inc, against two magnetometers watching one rotating dipole.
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
static uint32_t now_ms;
// Poll interval (POLL_MS, default 5) and how long a read holds the sensor's data registers (LOCK_MS, default 0)
static const double poll_s = (getenv("POLL_MS") ? atof(getenv("POLL_MS")) : 5) / 1000;
static const double lock_s = (getenv("LOCK_MS") ? atof(getenv("LOCK_MS")) : 0) / 1000;
#define ESP_LOGW(tag, ...) do { if (verbose) { printf("%.1f W %s: ", now_ms / 1000.0, tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define ESP_LOGI ESP_LOGW
#define ESP_LOGD(tag, ...) do { if (getenv("T")) { printf("%.1f D %s: ", now_ms / 1000.0, tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
template <typename... A> std::string str_sprintf(const char *f, A... a) { char b[256]; snprintf(b, sizeof b, f, a...); return b; }
struct Bin { bool state = false; int ons = 0; void publish_state(bool b) { if (b && !state) ons++; state = b; } };
struct Txt {
  std::string state; int bursts = 0;
  void publish_state(const std::string &s) { state = s; bursts += s.rfind("burstmon", 0) == 0; }
};
struct Rate { float state = 200; void publish_state(float f) { state = f; } };
struct Num { float state = 0; };
struct Led { void set_level(float) {} void set_period(int) {} };
struct { int reboots = 0; void safe_reboot() { reboots++; } } App;
uint32_t millis() { return now_ms; }

long g_errors, g_quarter_rotations_total, g_quarter_rotations_flow;
int g_samples[2], g_fresh[2], g_active_sensor = -1, g_preferred_sensor = 0;
float g_cal[24], g_disarm_s, g_led_level, g_poll_rate;
bool g_faulted[2], g_enabled[2] = {true, true};
Bin g_sensor_failure, g_leak_warning, g_leak_detected;
Txt g_leak_trigger, g_sensor_status;
Rate g_sensor_sample_rate;
Num g_simulate_flow;
Led g_led, g_led_blink;
void sensor_fault(int sensor, std::string reason);
// fault log: first non-ok flag per sensor
struct Flag { double t = -1; std::string why; } flags[2];
struct { void execute(int s, std::string r) {
  if (r != "ok" && r != "sampling noise" && r != "calibrating" && flags[s].t < 0) { flags[s].t = now_ms / 1000.0; flags[s].why = r; }
  sensor_fault(s, r);
} } g_sensor_fault;
int restarts[2];
// espleak stops polling a dead sensor between restarts; a restart polls it again
struct Qmc { bool polling = true; void stop_poller() { polling = false; } } qmc[2], *g_qmc_a = &qmc[0], *g_qmc_b = &qmc[1];
struct { void execute() { for (int s = 0; s < 2; s++) { restarts[s]++; qmc[s].polling = true; } } } g_power_cycle;
#define id(x) g_##x

void sensor_fault(int sensor, std::string reason) {
#include "sensor_fault.inc"
}
void sensor_update(int sensor, float x, float y, float z) {
#include "sensor_update.inc"
}
float sensor_flow() {
#include "sensor_flow.inc"
}

// ---- model ----
struct Mag {
  double R[3][3], pos[3], off[3], scale, sigma = 0.5, clock = 1, next_conv = 0, next_poll = 0, last_poll = -1;
  float held[3] = {0, 0, 0};
  // faults
  bool stuck = false, dead = false;
  double noise_mult = 1, amp_mult = 1, drop = 0;
  double drift[3] = {0, 0, 0};
  void init(int orient, double amp, std::mt19937 &rng) {
    std::mt19937 r2(1000 + orient);
    std::normal_distribution<double> n2(0, 1);
    double a = n2(r2), b = n2(r2), c = n2(r2), d = n2(r2), q = sqrt(a*a + b*b + c*c + d*d);
    a /= q; b /= q; c /= q; d /= q;
    double M[3][3] = {{a*a+b*b-c*c-d*d, 2*(b*c-a*d), 2*(b*d+a*c)},
                      {2*(b*c+a*d), a*a-b*b+c*c-d*d, 2*(c*d-a*b)},
                      {2*(b*d-a*c), 2*(c*d+a*b), a*a-b*b-c*c+d*d}};
    memcpy(R, M, sizeof R);
    double az = (orient % 7) * 0.9, h = ((orient % 5) - 2) * 0.01, rho = 0.03 + (orient % 3) * 0.01;
    pos[0] = rho * cos(az); pos[1] = rho * sin(az); pos[2] = h;
    std::normal_distribution<double> N(0, 30);
    for (int k = 0; k < 3; k++) off[k] = N(rng);
    std::uniform_real_distribution<double> U(-0.02, 0.02), P(0, 0.005);
    clock = 1 + U(rng);
    next_poll = P(rng);  // the first conversion is ready before the first poll
    scale = 1;
    double mx = 0;
    for (int i = 0; i < 360; i++) { double f[3]; field(i / 360.0, f); for (int k = 0; k < 3; k++) mx = max(mx, fabs(f[k])); }
    scale = amp / mx;
  }
  void field(double th, double *out) {
    double m[3] = {cos(2 * M_PI * th), sin(2 * M_PI * th), 0};
    double r = sqrt(pos[0]*pos[0] + pos[1]*pos[1] + pos[2]*pos[2]);
    double rh[3] = {pos[0] / r, pos[1] / r, pos[2] / r};
    double md = m[0]*rh[0] + m[1]*rh[1] + m[2]*rh[2];
    double B[3];
    for (int k = 0; k < 3; k++) B[k] = (3 * rh[k] * md - m[k]) / (r * r * r) * 1e-6 * scale;
    for (int i = 0; i < 3; i++) out[i] = R[i][0]*B[0] + R[i][1]*B[1] + R[i][2]*B[2];
  }
};

struct World {
  std::mt19937 rng;
  Mag mag[2];
  double t = 0, theta = 0, next_flow = 1;
  std::normal_distribution<double> N{0, 1};
  World(int seed, int orient, double amp) : rng(seed) {
    mag[0].init(orient, amp, rng);
    mag[1].init(orient + 17, amp, rng);  // a different position and orientation
  }
  void run(double dur, const std::function<double(double)> &rate) {
    double end = t + dur;
    const double dt = 0.0001;
    std::uniform_real_distribution<double> U(0, 1);
    while (t < end) {
      theta += rate(t) * dt;
      t += dt;
      now_ms = (uint32_t)(t * 1000);
      for (int s = 0; s < 2; s++) {
        Mag &m = mag[s];
        if (t >= m.next_conv) {
          // A conversion finishing while a read holds the data registers is lost (LOCK_MS, default off)
          if (!m.stuck && t - m.last_poll >= lock_s) {
            double f[3];
            m.field(theta, f);
            for (int k = 0; k < 3; k++) {
              double v = f[k] * m.amp_mult + m.off[k] + m.drift[k] * t + m.sigma * m.noise_mult * N(rng);
              v = std::clamp(v, -200.0, 200.0);
              m.held[k] = round(v / 0.00833) * 0.00833;
            }
          }
          m.next_conv += 0.005 * m.clock;
        }
        if (t >= m.next_poll) {
          if (qmc[s].polling && !m.dead && U(rng) >= m.drop) {
            sensor_update(s, m.held[0], m.held[1], m.held[2]);
            m.last_poll = t;
          }
          std::normal_distribution<double> J(0, 0.0003);
          m.next_poll += poll_s + J(rng);
        }
      }
      if (t >= next_flow) { sensor_flow(); next_flow += 1; }
    }
  }
};

static bool calibrated(int s) { return g_cal[12*s + 11] > 0; }

int main(int argc, char **argv) {
  std::string test = argv[1];
  int seed = atoi(argv[2]), orient = atoi(argv[3]);
  std::string fault = argc > 4 ? argv[4] : "";
  int which = argc > 5 ? atoi(argv[5]) : 0;
  double amp = 30;
  verbose = getenv("V");
  World w(seed, orient, amp);
  if (fault == "weak") w.mag[which].amp_mult = 0.15;
  // cold calibration: 60 s still, then flow at 1 cycle/s until both calibrated (or 600 s)
  w.run(60, [](double) { return 0.0; });
  double t0 = w.t;
  while (!(calibrated(0) && calibrated(1)) && w.t - t0 < 600) w.run(1, [](double) { return 1.0; });
  double caltime = w.t - t0;
  w.run(3, [](double) { return 0.0; });
  auto reset = [&]() { g_quarter_rotations_total = 0; g_errors = 0; g_leak_detected = Bin(); g_leak_trigger.bursts = 0; };
  // alarms from burstmon (flowmon also fires, e.g. on negative flow when the orientation makes forward read negative)
  auto burst = []() { return g_leak_trigger.bursts > 0; };
  // direction sign: forward 10 cycles
  reset(); w.run(10, [](double) { return 1.0; });
  int sign = g_quarter_rotations_total > 0 ? 1 : -1;
  printf("%s seed=%d orient=%d cal=%d%d caltime=%.0fs sign=%+d ", test.c_str(), seed, orient, calibrated(0), calibrated(1),
         caltime, sign);
  if (test == "rate") {
    for (double r = 5; r <= 80; r += (r < 40 ? 5 : 2)) {
      reset(); w.run(1000 / r, [r](double) { return r; }); w.run(1, [](double) { return 0.0; });
      long err = sign * g_quarter_rotations_total - 4000;
      printf("%g:%ld%s ", r, err, burst() ? "B" : "");
    }
  } else if (test == "backfwd") {
    reset(); w.run(100, [](double) { return 1.0; }); w.run(50.5 / 3, [](double) { return -3.0; }); w.run(1, [](double) { return 0.0; });
    printf("net_err=%ld", sign * g_quarter_rotations_total - 198);
  } else if (test == "osc") {
    for (double deg : {5.0, 20.0, 45.0, 90.0}) {
      reset(); double a = deg / 360;
      w.run(600, [&](double t) { return a * 2 * M_PI * cos(2 * M_PI * t); });
      printf("osc%g:net=%ld ", deg, g_quarter_rotations_total);
    }
  } else if (test == "still") {
    long worst = 0;
    for (int p = 0; p < 72; p++) {
      w.run(1.0 / 72 / 0.5, [](double) { return 0.5; });
      reset(); w.run(600 / 72.0 * 4, [](double) { return 0.0; });
      worst = max(worst, labs(g_quarter_rotations_total));
    }
    printf("worst_net=%ld", worst);
  } else if (test == "leak") {
    reset(); double s0 = w.t;
    while (g_quarter_rotations_total == 0 && w.t - s0 < 600) w.run(1, [](double) { return 0.01; });
    printf("first_step=%.0fs ", w.t - s0);
    w.run(3600, [](double) { return 0.01; });  // an hour of slow leak
    printf("leak1h_err=%ld", sign * g_quarter_rotations_total - 144);
  } else if (test == "drift") {
    // both offsets drift independently by up to 2x amplitude over 500 s of flow
    for (double k : {0.5, 2.0}) {
      for (int s = 0; s < 2; s++) {
        double d[3] = {w.N(w.rng), w.N(w.rng), w.N(w.rng)}, n = sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
        for (int i = 0; i < 3; i++) { w.mag[s].off[i] -= d[i] / n * k * amp / 500 * w.t; w.mag[s].drift[i] = d[i] / n * k * amp / 500; }
      }
      reset(); w.run(500, [](double) { return 2.0; });
      for (int s = 0; s < 2; s++) for (int i = 0; i < 3; i++) { w.mag[s].off[i] += w.mag[s].drift[i] * w.t; w.mag[s].drift[i] = 0; }
      w.run(1, [](double) { return 0.0; });
      printf("k%g:err=%ld ", k, sign * g_quarter_rotations_total - 4000);
    }
  } else if (test == "recal") {
    g_cal[11] = g_cal[23] = -1; g_sensor_fault.execute(0, "ok"); g_sensor_fault.execute(1, "ok");
    w.run(60, [](double) { return 0.0; });
    double s0 = w.t;
    while (!(calibrated(0) && calibrated(1)) && w.t - s0 < 600) w.run(1, [](double) { return 3.0; });
    reset(); w.run(10, [](double) { return 1.0; });
    printf("sign2=%s", !calibrated(0) ? "CAL_FAIL" : g_quarter_rotations_total > 0 ? "+1" : "-1");
  } else if (test == "burst") {
    for (double r : {20.0, 30.0, 40.0, 55.0, 70.0, 100.0}) {
      reset(); double s0 = w.t;
      w.run(4, [=](double t) { return min(r, r * (t - s0) / 2); }); w.run(2, [](double) { return 0.0; });
      printf("%g:%s ", r, burst() ? "ALARM" : "-");
    }
  } else if (test == "deadrec") {
    // which=0: A dead 60 s; 1: B; 2: both; then 120 s of flow (960 quarter rotations) after they recover
    for (int s = 0; s < 2; s++) if (which == s || which == 2) w.mag[s].dead = true;
    w.run(60, [](double) { return 2.0; });
    for (int s = 0; s < 2; s++) w.mag[s].dead = false;
    w.run(2, [](double) { return 2.0; });
    reset(); w.run(120, [](double) { return 2.0; }); w.run(1, [](double) { return 0.0; });
    printf("deadrec=%d err=%ld active=%d", which, sign * g_quarter_rotations_total - 960, g_active_sensor);
  } else if (test == "disabled") {
    // which sensor is disabled (as boot does for sensor_x_enabled: false), then 120 s of flow (960 quarter rotations)
    g_enabled[which] = false;
    g_sensor_fault.execute(which, "disabled");
    int cycles = restarts[0];
    reset(); w.run(120, [](double) { return 2.0; }); w.run(1, [](double) { return 0.0; });
    printf("disabled=%d err=%ld active=%d failure=%d cycles=%d", which, sign * g_quarter_rotations_total - 960,
           g_active_sensor, g_sensor_failure.state, restarts[0] - cycles);
  } else if (test == "fault") {
    // inject the fault, then 300 s of flow at 2 cycles/s (2400 quarter rotations)
    double fr = 2;
    Mag &m = w.mag[which];
    if (fault == "stuck") m.stuck = true;
    else if (fault == "noise10") m.noise_mult = 10;
    else if (fault == "collapse") m.amp_mult = 0.1;
    else if (fault == "dead") m.dead = true;
    else if (fault == "drop") m.drop = 0.2;
    reset(); double s0 = w.t;
    long at_flag = 0; bool seen = false;
    while (w.t - s0 < 300) {
      w.run(0.5, [fr](double) { return fr; });
      if (!seen && (flags[0].t >= 0 || flags[1].t >= 0)) { seen = true; at_flag = sign * g_quarter_rotations_total - (long)round(4 * fr * (w.t - s0)); }
    }
    w.run(1, [](double) { return 0.0; });
    long err = sign * g_quarter_rotations_total - (long)round(4 * fr * 300);
    printf("fault=%s on=%c ", fault.c_str(), 'A' + which);
    for (int s = 0; s < 2; s++) {
      if (flags[s].t >= 0) printf("flag%c=%s@%.1fs ", 'A' + s, flags[s].why.c_str(), flags[s].t - (fault == "weak" ? 0 : s0));
    }
    printf("err_at_flag=%ld err=%ld active=%d", at_flag, err, g_active_sensor);
  }
  bool healthy = test != "fault" && test != "deadrec" && test != "disabled";
  if (healthy) {
    for (int s = 0; s < 2; s++) if (flags[s].t >= 0) printf(" FALSEFLAG%c=%s@%.0f", 'A' + s, flags[s].why.c_str(), flags[s].t);
  }
  printf(" status=\"%s\" reboots=%d errors=%ld\n", g_sensor_status.state.c_str(), App.reboots, g_errors);
}
