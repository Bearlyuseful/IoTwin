#ifndef IOTWIN_COMPONENT_PARAMS_H
#define IOTWIN_COMPONENT_PARAMS_H

/**
 * @file component_params.h
 * @brief Power-model parameters from the component database (data/components).
 *
 * The light ECU simulator (can_sim) builds its two power paths (lamp output
 * and fan output) with built-in defaults (libs/power). This module replaces
 * those defaults with the parameters of real parts from the component
 * database, so the simulation runs on data with provenance instead of magic
 * numbers:
 *
 *  - lamp (resistive load):  rated_power, rated_voltage, power_factor
 *  - fuse:                   rated_a, melting_i2t, cooling_i2t
 *  - smart high-side switch: current_limit_a, restart_time
 *  - fan (motor load):       winding_ohm, spin_up_time_s, running_current
 *    (or rated_power/rated_voltage); the back-EMF is derived from the
 *    operating point (U - I_running * loop resistance).
 *
 * Component files are found by id: dots in the id become dashes and the file
 * is searched directly under the component directory and in its category
 * subdirectories, e.g. data/components/protection/generic-fuse-fan-40a2s.json.
 *
 * Portable C (file reading via libs/json), unit tested on the host.
 */

#include "power_path.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Maximum length of a component file path. */
#define COMPONENT_PATH_MAX 512

/** @brief Component ids used by the light demo (data/components). */
#define IOTWIN_COMPONENT_LAMP "generic.lamp-12v-21w"
#define IOTWIN_COMPONENT_LAMP_FUSE "generic.fuse-lamp-3a"
#define IOTWIN_COMPONENT_SWITCH "generic.hs-switch-12v"
#define IOTWIN_COMPONENT_FAN "generic.fan-12v"
#define IOTWIN_COMPONENT_FAN_FUSE "generic.fuse-fan-40a2s"

/**
 * @brief Searches the component file of @p component_id under @p dir.
 *
 * The id is turned into a file name (dots become dashes, ".json" appended)
 * and looked up directly under @p dir and in its subdirectories (category
 * folders such as "protection" or "actuators").
 *
 * @return true and the path in @p path_out, or false and a message in @p err.
 */
bool component_params_find_file(const char* dir, const char* component_id, char* path_out,
                                size_t path_size, char* err, size_t err_size);

/**
 * @brief Applies the motor parameters of a fan component to a PowerPath that
 *        was initialised with power_path_init_motor.
 *
 * Required parameters: winding_ohm, spin_up_time_s and the running current
 * (running_current, or rated_power/rated_voltage). The back-EMF follows from
 * the supply and the loop resistance so that the running current matches.
 */
bool component_params_apply_fan(const char* json_path, PowerPath* path, char* err, size_t err_size);

/** @brief Applies fuse parameters (melting_i2t required, rated_a and cooling_i2t optional). */
bool component_params_apply_fuse(const char* json_path, PowerPath* path, char* err, size_t err_size);

/** @brief Applies lamp parameters (rated_power and rated_voltage required, power_factor optional). */
bool component_params_apply_lamp(const char* json_path, PowerPath* path, char* err, size_t err_size);

/** @brief Applies smart switch parameters (at least one of current_limit_a, restart_time). */
bool component_params_apply_switch(const char* json_path, PowerPath* path, char* err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_COMPONENT_PARAMS_H */
