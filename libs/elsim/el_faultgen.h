#ifndef IOTWIN_EL_FAULTGEN_H
#define IOTWIN_EL_FAULTGEN_H

/**
 * @file el_faultgen.h
 * @brief Fault generator for training scenarios (product line: electrician training).
 *
 * Applies typical installation errors to a healthy ElModel, the way a house
 * can be wired wrong or age:
 *
 *   insulation      insulation fault L->PE at a load downstream of an RCD
 *   short           short circuit L-N at a load
 *   open-l          interrupted phase conductor feeding a load or socket
 *   open-n          interrupted neutral conductor of a circuit
 *   open-pe         interrupted protective conductor (no overcurrent sees it)
 *   wrong-breaker   breaker rated above what its downstream cable carries
 *   swap-n-pe       neutral and protective conductor swapped at a socket
 *   overload        an extra consumer raises the circuit current above In
 *
 * Targets are chosen deterministically (first suitable device/connection in
 * model order), so a seed always produces the same fault - a scenario can be
 * repeated exactly. The generator changes the model in place; there is no
 * undo, rebuild the installation from its data to get a healthy house.
 *
 * The generator injects the fault; finding and fixing it (rule engine,
 * measurements, training flow) is the next step (docs/dev/electrical.md).
 */

#include <stdint.h>

#include "elsim.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  EL_FGEN_INSULATION,    /**< insulation fault L->PE at a load: the RCD should trip */
  EL_FGEN_SHORT,         /**< short circuit L-N at a load: the breaker should trip */
  EL_FGEN_OPEN_L,        /**< interrupted phase conductor */
  EL_FGEN_OPEN_N,        /**< interrupted neutral conductor */
  EL_FGEN_OPEN_PE,       /**< interrupted protective conductor */
  EL_FGEN_WRONG_BREAKER, /**< breaker rated too high for its downstream cable */
  EL_FGEN_SWAP_N_PE,     /**< N and PE swapped at a socket downstream of the RCD */
  EL_FGEN_OVERLOAD,      /**< extra consumer on a circuit: current above In */
  EL_FGEN_TYPES
} ElFaultKind;

typedef struct {
  ElFaultKind kind;
  char description[EL_TEXT_MAX]; /**< what was changed, for logs and scenarios */
  char target[EL_ID_MAX];        /**< device or connection id the fault was applied to */
  double value;                  /**< fault resistance (Ohm), breaker rating (A),
                                      added power (W) or 0 */
  double original;               /**< value before the fault (wrong-breaker: the
                                      rating the breaker had), 0 if not applicable */
} ElFaultPlan;

/** @name Names */
/**@{*/
const char* el_faultgen_kind_name(ElFaultKind kind);
/** @return false for an unknown name. */
bool el_faultgen_kind_from_name(const char* name, ElFaultKind* kind);
/**@}*/

/**
 * @brief Applies one fault of @p kind to the first suitable target.
 * @param plan receives kind, description, target and value (may be NULL).
 * @return false if the installation has no suitable target (nothing changes).
 */
bool el_faultgen_apply(ElModel* model, ElFaultKind kind, ElFaultPlan* plan);

/**
 * @brief Applies 1..3 random faults with a deterministic generator (@p seed).
 *
 * Kinds are shuffled with the seed and values (fault resistance, short
 * resistance) are randomized; targets already used by an earlier fault of
 * this call are skipped. @p plans must hold @p max entries.
 * @return The number of faults applied (0 if no kind fits the installation).
 */
size_t el_faultgen_random(ElModel* model, uint32_t seed, ElFaultPlan* plans, size_t max_plans);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_EL_FAULTGEN_H */
