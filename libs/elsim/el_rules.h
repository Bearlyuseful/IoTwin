#ifndef IOTWIN_EL_RULES_H
#define IOTWIN_EL_RULES_H

/**
 * @file el_rules.h
 * @brief Installation checks as data (product line: electrician training).
 *
 * A rule is a small table entry (id + description in own words) plus a check
 * function over an ElModel. The checks answer questions a qualified electrician
 * asks when inspecting a house; the wording is ours, not DIN VDE text
 * (copyright - see PLAN, Product 3).
 *
 * Static rules need no time: they inspect the wiring and the ratings
 * (protection ratio, RCD coverage, conductor continuity, overheated cables,
 * tripped protection). Run them on the loaded installation; run the dynamic
 * ones after el_model_step so the results reflect the solved state.
 *
 * The generator injects the fault; the rule engine is what a trainee (or a
 * tutor) uses to find it: apply one el_faultgen fault, run the rules, the
 * matching rule fails.
 */

#include <stdbool.h>
#include <stddef.h>

#include "elsim.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Result of one check. */
typedef enum {
  EL_RULE_PASS, /**< the installation satisfies the rule */
  EL_RULE_FAIL, /**< a real defect: fix before energising */
  EL_RULE_WARN, /**< unusual, worth looking at, not a defect */
  EL_RULE_NA    /**< the rule does not apply (nothing to check) */
} ElRuleVerdict;

/** @brief One check, as data: id + what it checks, in own words. */
typedef struct {
  char id[EL_ID_MAX];
  char description[EL_TEXT_MAX];
} ElRule;

/** @brief Outcome of one check on one target. */
typedef struct {
  char id[EL_ID_MAX];     /**< rule id, see el_rules_table */
  ElRuleVerdict verdict;
  char target[EL_ID_MAX]; /**< device or cable the result is about, "" = the whole house */
  double value;           /**< measured or rated quantity behind the verdict */
  char message[EL_TEXT_MAX];
} ElRuleResult;

/** @brief Verdict as a short name ("pass", "fail", "warn", "n/a"). */
const char* el_rule_verdict_name(ElRuleVerdict verdict);

/**
 * @brief Fills @p rules with the table of all checks.
 * @return Number of rules written (never more than @p max).
 */
size_t el_rules_table(ElRule* rules, size_t max);

/**
 * @brief Runs the checks over @p model.
 *
 * @param rule_id Run only this rule (NULL or "*" = all), false if unknown.
 * @return Number of results written to @p results.
 */
size_t el_rules_run(const ElModel* model, const char* rule_id, ElRuleResult* results, size_t max);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_EL_RULES_H */
