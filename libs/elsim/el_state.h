#ifndef IOTWIN_EL_STATE_H
#define IOTWIN_EL_STATE_H

/**
 * @file el_state.h
 * @brief Saving and loading the runtime state of an installation (PLAN: "saving
 *        and loading a house").
 *
 * The installation itself (topology, devices, cables) comes from its data file
 * (el_install.h); the state file stores only what el_model_step changes:
 * breaker/fuse/RCD trips, switch and dimmer positions, the thermal state of
 * every cable and interrupted conductors, plus the simulation time. State
 * entries are matched by id, so a state loads into a model built from the
 * same installation file; unknown ids are skipped.
 *
 * Format: one JSON object, "format": "iotwin-state-1".
 */

#include <stdbool.h>
#include <stddef.h>

#include "elsim.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Serialises the runtime state. @return false if @p out is too small. */
bool el_state_save_json(const ElModel* model, char* out, size_t out_size);

/** @brief Applies a state saved by el_state_save_json to a model of the same
 *  installation. @return false on a JSON error, with a message in @p err. */
bool el_state_load_json(ElModel* model, const char* text, char* err, size_t err_size);

/** @brief el_state_save_json to a file (created/overwritten). */
bool el_state_save_file(const ElModel* model, const char* path);

/** @brief el_state_load_json from a file. */
bool el_state_load_file(ElModel* model, const char* path, char* err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_EL_STATE_H */
