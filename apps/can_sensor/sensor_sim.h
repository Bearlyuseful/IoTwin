#ifndef IOTWIN_SENSOR_SIM_H
#define IOTWIN_SENSOR_SIM_H

/**
 * @file sensor_sim.h
 * @brief Simulated ambient light sensor (E2 step 3).
 *
 * Sends SENSOR_DATA (0x202) cyclically: data[0..1] = AmbientLux (little
 * endian, 1 lx/bit), data[2] bit 0 = SensorOk. The lux value can be set
 * directly or ramped down ("dusk") so scenarios can drive the light ECU's
 * automatic mode across its thresholds.
 *
 * The logic is free of I/O and time sources (time comes in via step) so it
 * can be unit tested.
 */

#include <stdbool.h>
#include <stdint.h>

#include "can_frame.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SENSOR_SIM_ID_SENSOR_DATA 0x202u
#define SENSOR_SIM_DEFAULT_PERIOD_MS 300u
#define SENSOR_SIM_DEFAULT_LUX 500u

typedef struct {
  uint16_t lux;           /**< Current ambient light in lx. */
  uint16_t start_lux;     /**< Ramp start value. */
  uint16_t target_lux;    /**< Ramp target value. */
  uint64_t ramp_start_ms; /**< Time the ramp started. */
  uint32_t ramp_ms;       /**< Ramp duration, 0 = no ramp. */
  bool sensor_ok;         /**< SensorOk bit of the transmitted frame. */
  bool dirty;             /**< Value changed since the last frame. */
  uint32_t period_ms;     /**< Cyclic send period. */
  uint64_t last_send_ms;  /**< Time of the last SENSOR_DATA. */
  uint64_t last_step_ms;  /**< Time of the last step (ramp resolution). */
  bool started;           /**< First step executed. */
} SensorSim;

/** @brief Initialises the sensor (ok, at @p initial_lux, sends immediately). */
void sensor_sim_init(SensorSim* sensor, uint32_t period_ms, uint16_t initial_lux);

/** @brief Sets the lux value directly (cancels a running ramp). */
void sensor_sim_set_lux(SensorSim* sensor, uint16_t lux);

/**
 * @brief Starts a ramp from the current value to @p target over @p duration_ms.
 * @param now_ms Current monotonic time.
 */
void sensor_sim_dusk(SensorSim* sensor, uint64_t now_ms, uint16_t target, uint32_t duration_ms);

/** @brief Sets the SensorOk bit (false = faulty sensor frame). */
void sensor_sim_set_sensor_ok(SensorSim* sensor, bool ok);

/**
 * @brief Runs one step; fills @p out with a SENSOR_DATA frame when one is due
 * (cyclic period or changed value).
 * @return true if @p out has to be sent.
 */
bool sensor_sim_step(SensorSim* sensor, uint64_t now_ms, CanFrame* out);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_SENSOR_SIM_H */
