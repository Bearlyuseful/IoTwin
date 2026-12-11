#ifndef IOTWIN_CAN_ERROR_H
#define IOTWIN_CAN_ERROR_H

/**
 * @file can_error.h
 * @brief CAN controller error confinement after ISO 11898-1 (PLAN item D).
 *
 * Every node watches its own transmissions and receptions with error
 * counters (TEC/REC). A transmission that ends in an error frame raises the
 * TEC by 8, a reception error raises the REC by 8; one successful
 * transmission or reception lowers the matching counter by 1.
 *
 *   TEC < 128 and REC < 128   error active   (active error flags)
 *   TEC >= 128 or REC >= 128  error passive  (passive error flags)
 *   TEC >= 256                bus-off        (node leaves the bus for
 *                                             transmission, reception stays on)
 *
 * A bus-off node is left after the bus-off recovery sequence: real
 * controllers wait for 128 occurrences of 11 consecutive recessive bits
 * (~2.8 ms at 500 kbit/s); this model waits a configurable time instead so
 * the recovery is observable in scenarios (default 1000 ms).
 *
 * Simplifications (documented): the virtual bus has no bit-level errors, so
 * error events are injected per node (can_sim: 'fault buserror'/'fault
 * busoff'); TEC saturates at 256 and REC at 255; after recovery the TEC is
 * 0 and the REC is kept; RX error injection is not modelled in can_sim yet.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default bus-off recovery time of the simulation (ms). */
#define CAN_ERROR_BUSOFF_RECOVERY_MS_DEFAULT 1000u

/** @brief State of the error confinement of one node. */
typedef enum {
  CAN_ERROR_ACTIVE = 0,  /**< TEC < 128 and REC < 128 */
  CAN_ERROR_PASSIVE = 1, /**< TEC >= 128 or REC >= 128 */
  CAN_ERROR_BUS_OFF = 2  /**< TEC >= 256: transmissions suspended */
} CanErrorState;

typedef struct {
  uint16_t tec;             /**< transmit error counter (0..256) */
  uint16_t rec;             /**< receive error counter (0..255) */
  uint32_t recovery_ms;     /**< bus-off recovery time in ms */
  uint64_t busoff_until_ms; /**< 0 = not in bus-off, else the recovery deadline */
} CanErrorCounters;

/** @brief Initialises the counters error active; recovery_ms 0 uses the default. */
void can_error_init(CanErrorCounters* counters, uint32_t recovery_ms);

/** @brief Successful transmission: TEC decreases by 1, not below 0. */
void can_error_tx_success(CanErrorCounters* counters);

/** @brief A transmission ended in an error frame: TEC += 8; TEC >= 256 -> bus-off. */
void can_error_tx_error(CanErrorCounters* counters, uint64_t now_ms);

/** @brief Reception error: REC += 8, saturates at 255. */
void can_error_rx_error(CanErrorCounters* counters);

/** @brief Successful reception: REC decreases by 1, not below 0. */
void can_error_rx_success(CanErrorCounters* counters);

/**
 * @brief Current state. Leaving bus-off (now_ms >= deadline) resets the TEC
 *        to 0 and keeps the REC (ISO 11898-1 recovery sequence).
 */
CanErrorState can_error_state(CanErrorCounters* counters, uint64_t now_ms);

/** @brief True while the node is in bus-off (pure check, no recovery). */
bool can_error_is_bus_off(const CanErrorCounters* counters, uint64_t now_ms);

/** @brief "error-active", "error-passive" or "bus-off". */
const char* can_error_state_name(CanErrorState state);

/** @brief Forces bus-off now (injected fault); returns the previous state. */
CanErrorState can_error_force_bus_off(CanErrorCounters* counters, uint64_t now_ms);

/** @brief Leaves bus-off immediately (test bench cleared the fault). */
void can_error_force_recovery(CanErrorCounters* counters);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_CAN_ERROR_H */
