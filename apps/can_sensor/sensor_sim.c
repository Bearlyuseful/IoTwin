#include "sensor_sim.h"

void sensor_sim_init(SensorSim* sensor, uint32_t period_ms, uint16_t initial_lux) {
  sensor->lux = initial_lux;
  sensor->start_lux = initial_lux;
  sensor->target_lux = initial_lux;
  sensor->ramp_start_ms = 0;
  sensor->ramp_ms = 0;
  sensor->sensor_ok = true;
  sensor->dirty = true;
  sensor->period_ms = period_ms;
  sensor->last_send_ms = 0;
  sensor->last_step_ms = 0;
  sensor->started = false;
}

void sensor_sim_set_lux(SensorSim* sensor, uint16_t lux) {
  sensor->ramp_ms = 0;
  if (sensor->lux != lux) {
    sensor->lux = lux;
    sensor->start_lux = lux;
    sensor->target_lux = lux;
    sensor->dirty = true;
  }
}

void sensor_sim_dusk(SensorSim* sensor, uint64_t now_ms, uint16_t target, uint32_t duration_ms) {
  sensor->start_lux = sensor->lux;
  sensor->target_lux = target;
  sensor->ramp_start_ms = now_ms;
  sensor->ramp_ms = duration_ms;
  sensor->dirty = true;
}

void sensor_sim_set_sensor_ok(SensorSim* sensor, bool ok) {
  if (sensor->sensor_ok != ok) {
    sensor->sensor_ok = ok;
    sensor->dirty = true;
  }
}

static void update_ramp(SensorSim* sensor, uint64_t now_ms) {
  if (sensor->ramp_ms == 0 || now_ms < sensor->ramp_start_ms) {
    return;
  }
  const uint64_t elapsed = now_ms - sensor->ramp_start_ms;
  uint16_t value;
  if (elapsed >= sensor->ramp_ms) {
    value = sensor->target_lux;
    sensor->ramp_ms = 0; /* the ramp is finished */
  } else {
    /* Linear interpolation, rounded; 32 bit is enough for the product of a
     * 16 bit delta and the elapsed fraction. */
    const int32_t delta = (int32_t)sensor->target_lux - (int32_t)sensor->start_lux;
    value = (uint16_t)((int32_t)sensor->start_lux + delta * (int32_t)(elapsed * 1000u / sensor->ramp_ms) / 1000);
  }
  if (sensor->lux != value) {
    sensor->lux = value;
    sensor->dirty = true;
  }
}

bool sensor_sim_step(SensorSim* sensor, uint64_t now_ms, CanFrame* out) {
  if (!sensor->started) {
    sensor->started = true;
    sensor->last_step_ms = now_ms;
  }
  update_ramp(sensor, now_ms);

  /* The first frame is covered by the initial dirty flag. */
  const bool periodic = now_ms - sensor->last_send_ms >= sensor->period_ms;
  if (!sensor->dirty && !periodic) {
    sensor->last_step_ms = now_ms;
    return false;
  }

  const uint8_t payload[3] = {(uint8_t)(sensor->lux & 0xFFu), (uint8_t)(sensor->lux >> 8),
                              sensor->sensor_ok ? 0x01u : 0x00u};
  can_frame_set(out, SENSOR_SIM_ID_SENSOR_DATA, false, payload, sizeof(payload));
  sensor->last_send_ms = now_ms;
  sensor->last_step_ms = now_ms;
  sensor->dirty = false;
  return true;
}
