#include "light_ecu.h"

void light_ecu_init(LightEcu* ecu, uint32_t cycle_ms) {
  ecu->lamp_on = false;
  ecu->switch_on = false;
  ecu->output_inhibit = false;
  ecu->level = LIGHT_ECU_DEFAULT_LEVEL;
  ecu->cycle_ms = cycle_ms;
  ecu->blink_period_ms = 0;
  ecu->last_send_ms = 0;
  ecu->last_toggle_ms = 0;
  ecu->dirty = true;
  ecu->started = false;
  ecu->auto_mode = false;
  ecu->sensor_ok = false;
  ecu->sensor_rx_pending = false;
  ecu->lux = 0;
  ecu->last_sensor_rx_ms = 0;
  ecu->lux_on_threshold = LIGHT_ECU_LUX_TURN_ON;
  ecu->lux_off_threshold = LIGHT_ECU_LUX_TURN_OFF;
}

bool light_ecu_on_frame(LightEcu* ecu, const CanFrame* frame) {
  if (frame->extended || frame->rtr || frame->dlc < 1) {
    return false;
  }
  if (frame->id == LIGHT_ECU_ID_DIMMER_CMD) {
    ecu->auto_mode = false; /* manual command overrides the automatic mode */
    light_ecu_set_level(ecu, frame->data[0]);
    return true;
  }
  if (frame->id == LIGHT_ECU_ID_SENSOR_DATA) {
    if (frame->dlc < 3) {
      return true; /* valid id but malformed: treated as a faulty sensor */
    }
    if ((frame->data[2] & 0x01u) == 0) {
      ecu->sensor_ok = false;
      ecu->sensor_rx_pending = false;
      return true;
    }
    ecu->lux = (uint16_t)((uint16_t)frame->data[0] | ((uint16_t)frame->data[1] << 8));
    ecu->sensor_rx_pending = true;
    return true;
  }
  if (frame->id != LIGHT_ECU_ID_SWITCH_STATE) {
    return false;
  }
  ecu->auto_mode = false; /* manual command overrides the automatic mode */
  ecu->switch_on = (frame->data[0] & 0x01u) != 0;
  light_ecu_set_lamp(ecu, ecu->switch_on);
  return true;
}

void light_ecu_set_lamp(LightEcu* ecu, bool on) {
  ecu->blink_period_ms = 0;
  if (ecu->lamp_on != on) {
    ecu->lamp_on = on;
    ecu->dirty = true;
  }
}

void light_ecu_set_level(LightEcu* ecu, uint32_t percent) {
  const uint8_t level = (uint8_t)(percent > 100u ? 100u : percent);
  if (ecu->level != level) {
    ecu->level = level;
    ecu->dirty = true;
  }
}

void light_ecu_set_blink(LightEcu* ecu, uint32_t period_ms) {
  ecu->blink_period_ms = period_ms;
  ecu->started = ecu->started && period_ms == 0; /* restart the blink phase on the next step */
}

void light_ecu_set_auto_mode(LightEcu* ecu, bool on) {
  ecu->auto_mode = on;
  if (on) {
    ecu->blink_period_ms = 0; /* blinking and automatic control conflict */
  }
}

uint8_t light_ecu_auto_level(uint16_t lux) {
  if (lux >= 80u) {
    return 20u; /* clamped for daylight */
  }
  return (uint8_t)(100u - lux);
}

void light_ecu_set_output_inhibit(LightEcu* ecu, bool inhibit) {
  if (ecu->output_inhibit != inhibit) {
    ecu->output_inhibit = inhibit;
    ecu->dirty = ecu->dirty || ecu->lamp_on; /* the output changes only if the lamp is commanded on */
  }
}

bool light_ecu_output(const LightEcu* ecu) { return ecu->lamp_on && !ecu->output_inhibit; }

void light_ecu_request_send(LightEcu* ecu) { ecu->dirty = true; }

bool light_ecu_step(LightEcu* ecu, uint64_t now_ms, CanFrame* out, bool* state_changed) {
  bool changed = false;
  if (!ecu->started) {
    ecu->started = true;
    ecu->last_toggle_ms = now_ms;
  }

  /* Sensor supervision: a received frame is applied here (the pure logic has
   * no time source), then the timeout drops an invalid sensor. */
  if (ecu->sensor_rx_pending) {
    ecu->sensor_ok = true;
    ecu->last_sensor_rx_ms = now_ms;
    ecu->sensor_rx_pending = false;
  } else if (ecu->sensor_ok && now_ms - ecu->last_sensor_rx_ms > LIGHT_ECU_SENSOR_TIMEOUT_MS) {
    ecu->sensor_ok = false;
  }

  if (ecu->auto_mode && ecu->sensor_ok) {
    if (!ecu->lamp_on) {
      if (ecu->lux < ecu->lux_on_threshold) {
        light_ecu_set_lamp(ecu, true);
        light_ecu_set_level(ecu, light_ecu_auto_level(ecu->lux));
      }
    } else if (ecu->lux > ecu->lux_off_threshold) {
      light_ecu_set_lamp(ecu, false);
    } else {
      /* On and inside the hysteresis band: only adapt the brightness. */
      light_ecu_set_level(ecu, light_ecu_auto_level(ecu->lux));
    }
  }

  if (ecu->blink_period_ms > 0 && now_ms - ecu->last_toggle_ms >= ecu->blink_period_ms) {
    ecu->lamp_on = !ecu->lamp_on;
    ecu->last_toggle_ms = now_ms;
    ecu->dirty = true;
  }

  bool send = ecu->dirty;
  if (send) {
    changed = true;
  } else if (ecu->cycle_ms > 0 && now_ms - ecu->last_send_ms >= ecu->cycle_ms) {
    send = true;
  }

  if (state_changed != NULL) {
    *state_changed = changed;
  }
  if (!send) {
    return false;
  }

  const uint8_t payload[2] = {light_ecu_output(ecu) ? 0x01u : 0x00u, ecu->level};
  can_frame_set(out, LIGHT_ECU_ID_LAMP_CMD, false, payload, 2);
  ecu->last_send_ms = now_ms;
  ecu->dirty = false;
  return true;
}
