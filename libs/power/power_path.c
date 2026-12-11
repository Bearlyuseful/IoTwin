#include "power_path.h"

#include <string.h>

void power_path_init(PowerPath* path) {
  memset(path, 0, sizeof(*path));
  path->supply.open_circuit_v = 12.6;
  path->supply.internal_ohm = 0.05;
  path->fuse.rated_a = 3.0;
  path->fuse.melting_i2t = 40.0;
  path->fuse.cooling_i2t = 5.0;
  path->output.current_limit_a = 15.0;
  path->output.restart_ms = 100;
  path->load.rated_power_w = 21.0;
  path->load.rated_voltage_v = 12.0;
  path->load.power_factor = 1.0;
  path->wire_ohm = 0.02;
}

double power_path_nominal_current(const PowerPath* path) {
  if (path->motor.enabled) {
    /* Running current at nominal speed and the present supply voltage. */
    const double loop = path->motor.winding_ohm + path->supply.internal_ohm + path->wire_ohm;
    const double u = path->supply.open_circuit_v - path->motor.back_emf_v;
    return loop > 0.0 && u > 0.0 ? u / loop : 0.0;
  }
  return path->load.rated_voltage_v > 0.0 ? path->load.rated_power_w / path->load.rated_voltage_v : 0.0;
}

void power_path_init_motor(PowerPath* path) {
  power_path_init(path);
  path->motor.enabled = true;
  path->motor.winding_ohm = 1.68;
  path->motor.back_emf_v = 10.08; /* 5 x the locked rotor current at this winding */
  path->motor.mech_time_s = 1.0;
}

void power_path_replace_fuse(PowerPath* path) {
  path->fuse.blown = false;
  path->fuse.heat = 0.0;
  if (path->motor.enabled) {
    path->motor.speed_pu = 0.0; /* the rotor stands until the output switches on */
  }
}

/* Advances the rotor speed (per unit): motor torque proportional to the
 * current, fan torque proportional to the speed squared. Substeps of at most
 * 20 ms keep the explicit integration stable for any dt; the current is
 * recomputed from the present speed at every substep (the back-EMF grows
 * while the rotor accelerates). Returns the current at the end of the step
 * and reports the mean square current (for the fuse, the winding inductance
 * smooths it) and the peak current (for the switch protection). */
static double step_motor(PowerPath* path, double u_app, double dt_s, double* load_v,
                         double* mean_squared, double* peak_a) {
  MotorLoad* motor = &path->motor;
  const double loop = motor->winding_ohm + path->supply.internal_ohm + path->wire_ohm;
  const double nominal = power_path_nominal_current(path);

  if (motor->stalled) {
    motor->speed_pu = 0.0;
  }

  double current = loop > 0.0 ? (u_app - motor->speed_pu * motor->back_emf_v) / loop : 0.0;
  if (current < 0.0) {
    current = 0.0; /* the high-side switch cannot sink (no regenerative braking) */
  }

  double sum_squared = 0.0;
  double peak = current;
  double remaining = dt_s;
  while (remaining > 0.0 && !motor->stalled) {
    const double h = remaining > 0.02 ? 0.02 : remaining;
    current = loop > 0.0 ? (u_app - motor->speed_pu * motor->back_emf_v) / loop : 0.0;
    if (current < 0.0) {
      current = 0.0;
    }
    if (current > peak) {
      peak = current;
    }
    sum_squared += current * current * h;
    const double torque = (current - nominal * motor->speed_pu * motor->speed_pu) / motor->mech_time_s;
    motor->speed_pu += torque * h;
    if (motor->speed_pu > 1.5) {
      motor->speed_pu = 1.5;
    }
    remaining -= h;
  }
  if (motor->stalled) {
    motor->speed_pu = 0.0;
    current = loop > 0.0 ? u_app / loop : 0.0; /* the locked rotor current */
    if (current < 0.0) {
      current = 0.0;
    }
    peak = current;
    sum_squared = current * current * dt_s;
  }

  *load_v = u_app - current * path->wire_ohm;
  *mean_squared = dt_s > 0.0 ? sum_squared / dt_s : 0.0;
  *peak_a = peak;
  return current;
}

/* Rotor coasts while the output is off (no current through the switch). */
static void coast_motor(PowerPath* path, double dt_s) {
  MotorLoad* motor = &path->motor;
  if (!motor->stalled) {
    motor->speed_pu -= (motor->speed_pu / (4.0 * motor->mech_time_s)) * dt_s;
    if (motor->speed_pu < 0.0) {
      motor->speed_pu = 0.0;
    }
  }
}

static void cool_fuse(Fuse* fuse, double dt_s) {
  fuse->heat -= fuse->cooling_i2t * dt_s;
  if (fuse->heat < 0.0) {
    fuse->heat = 0.0;
  }
}

void power_path_step(PowerPath* path, bool on, double duty, uint32_t dt_ms, PowerReading* reading) {
  const double dt_s = (double)dt_ms / 1000.0;
  const double u0 = path->supply.open_circuit_v;
  memset(reading, 0, sizeof(*reading));
  reading->supply_v = u0;

  if (duty < 0.0) {
    duty = 0.0;
  } else if (duty > 1.0) {
    duty = 1.0;
  }

  /* Protection: restart attempt after restart_ms; switching off resets it. */
  SmartSwitch* output = &path->output;
  if (output->tripped) {
    output->tripped_ms += dt_ms;
    if (!on || output->tripped_ms >= output->restart_ms) {
      output->tripped = false;
      output->tripped_ms = 0;
    }
  }

  const bool conducting = on && duty > 0.0 && !path->fuse.blown && !output->tripped && !path->load.open;
  if (!conducting) {
    cool_fuse(&path->fuse, dt_s);
    if (path->motor.enabled) {
      coast_motor(path, dt_s);
      reading->speed_pu = path->motor.speed_pu;
    }
    reading->tripped = output->tripped;
    reading->fuse_blown = path->fuse.blown;
    return;
  }

  if (path->motor.enabled) {
    const double u_app = duty * (u0 - 0.0);
    /* Short to ground: the winding is bypassed, the full current flows. */
    if (path->load.shorted) {
      const double short_a = u0 / (path->supply.internal_ohm + path->wire_ohm);
      if (short_a > output->current_limit_a) {
        output->tripped = true;
        output->tripped_ms = 0;
        cool_fuse(&path->fuse, dt_s);
        reading->tripped = true;
        reading->fuse_blown = path->fuse.blown;
        reading->speed_pu = path->motor.speed_pu;
        return;
      }
    }
    double load_v = 0.0;
    double mean_squared = 0.0;
    double peak_a = 0.0;
    const double current = step_motor(path, u_app, dt_s, &load_v, &mean_squared, &peak_a);
    if (peak_a > output->current_limit_a) {
      output->tripped = true;
      output->tripped_ms = 0;
      cool_fuse(&path->fuse, dt_s);
      reading->tripped = true;
      reading->fuse_blown = path->fuse.blown;
      reading->speed_pu = path->motor.speed_pu;
      return;
    }
    /* The winding inductance smooths the current: the fuse sees the mean
     * square of the continuous current, not the PWM average. */
    const double rms_squared = mean_squared;
    Fuse* fuse = &path->fuse;
    const double rated_squared = fuse->rated_a * fuse->rated_a;
    if (rms_squared > rated_squared) {
      fuse->heat += (rms_squared - rated_squared) * dt_s;
      if (fuse->heat >= fuse->melting_i2t) {
        fuse->blown = true;
      }
    } else {
      cool_fuse(fuse, dt_s);
    }
    reading->current_a = current;
    reading->supply_v = u0 - current * path->supply.internal_ohm;
    reading->load_v = load_v;
    reading->power_w = load_v * current;
    reading->duty = duty;
    reading->fuse_blown = fuse->blown;
    reading->speed_pu = path->motor.speed_pu;
    return;
  }

  double load_ohm = 0.0;
  if (!path->load.shorted) {
    const double power = path->load.rated_power_w * (path->load.power_factor > 0.0 ? path->load.power_factor : 1.0);
    load_ohm = power > 0.0 ? path->load.rated_voltage_v * path->load.rated_voltage_v / power : 1e9;
  }
  const double on_current = u0 / (path->supply.internal_ohm + path->wire_ohm + load_ohm);

  if (on_current > output->current_limit_a) {
    /* Shutdown within microseconds: no lasting current, the fuse does not notice. */
    output->tripped = true;
    output->tripped_ms = 0;
    cool_fuse(&path->fuse, dt_s);
    reading->tripped = true;
    reading->fuse_blown = path->fuse.blown;
    return;
  }

  const double average = duty * on_current;
  const double rms_squared = duty * on_current * on_current;
  Fuse* fuse = &path->fuse;
  const double rated_squared = fuse->rated_a * fuse->rated_a;
  if (rms_squared > rated_squared) {
    fuse->heat += (rms_squared - rated_squared) * dt_s;
    if (fuse->heat >= fuse->melting_i2t) {
      fuse->blown = true;
    }
  } else {
    cool_fuse(fuse, dt_s);
  }

  reading->current_a = average;
  reading->supply_v = u0 - average * path->supply.internal_ohm;
  reading->load_v = average * load_ohm;
  reading->power_w = rms_squared * load_ohm;
  reading->duty = duty;
  reading->fuse_blown = fuse->blown;
}
