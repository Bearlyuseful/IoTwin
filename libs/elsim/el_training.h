#ifndef IOTWIN_EL_TRAINING_H
#define IOTWIN_EL_TRAINING_H

/**
 * @file el_training.h
 * @brief Training flow for product 3 (electrician training): the five safety
 *        rules as a stage machine, then assessment.
 *
 * The flow mirrors the five safety rules of electrical work (isolate, secure
 * against re-connection, prove dead, fix, restore) as stages:
 *
 *   EL_TRAIN_ISOLATE  open the breaker that feeds the faulty circuit
 *   EL_TRAIN_VERIFY   prove dead: measure < EL_SAFE_VOLTAGE at the fault
 *   EL_TRAIN_FIX      remove the fault (clear it; a wrong-breaker fault is
 *                     fixed by putting the original rating back)
 *   EL_TRAIN_RESTORE  close the breaker again
 *   EL_TRAIN_DONE
 *
 * Out-of-order actions are refused. The score is 20 per completed stage; a
 * finished training that leaves no failing rule check scores 100.
 */

#include "el_faultgen.h"
#include "elsim.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  EL_TRAIN_ISOLATE,
  EL_TRAIN_VERIFY,
  EL_TRAIN_FIX,
  EL_TRAIN_RESTORE,
  EL_TRAIN_DONE
} ElTrainStage;

typedef struct {
  ElTrainStage stage;
  ElFaultPlan plan;   /**< the injected fault (kind, target, description) */
  bool rules[5];      /**< five safety rules, in order, as they were proven */
  double score;       /**< 0..100 */
} ElTraining;

/** @name The five safety rules, in order (own wording, DIN VDE texts are
 *  copyrighted - see PLAN.md). */
/**@{*/
const char* el_training_rule_name(int rule);   /**< 0..4, NULL outside */
const char* el_training_rule_text(int rule);
/**@}*/

/** @brief Injects one fault of @p kind and starts the flow at EL_TRAIN_ISOLATE. */
bool el_training_begin(ElModel* model, ElTraining* training, ElFaultKind kind);

/** @brief Opens @p breaker (must be a breaker feeding the faulty circuit). */
bool el_training_isolate(ElModel* model, ElTraining* training, const char* breaker);

/** @brief Proves the fault location dead: voltage(a,b) < EL_SAFE_VOLTAGE. */
bool el_training_verify(ElModel* model, ElTraining* training, const char* a, const char* b);

/** @brief Removes the fault; for a wrong breaker the original rating returns. */
bool el_training_fix(ElModel* model, ElTraining* training);

/** @brief Closes @p breaker again and finishes the flow. */
bool el_training_restore(ElModel* model, ElTraining* training, const char* breaker);

/** @brief 0..100: 20 per completed stage, 100 when done and no rule fails. */
double el_training_score(const ElModel* model, const ElTraining* training);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_EL_TRAINING_H */
