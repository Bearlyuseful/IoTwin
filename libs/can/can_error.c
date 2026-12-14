#include "can_error.h"

#define CAN_ERROR_TEC_BUS_OFF 256u
#define CAN_ERROR_TEC_PASSIVE 128u
#define CAN_ERROR_REC_PASSIVE 128u
#define CAN_ERROR_REC_MAX 255u

void can_error_init(CanErrorCounters* counters, uint32_t recovery_ms) {
  counters->tec = 0;
  counters->rec = 0;
  counters->recovery_ms = recovery_ms > 0 ? recovery_ms : CAN_ERROR_BUSOFF_RECOVERY_MS_DEFAULT;
  counters->busoff_until_ms = 0;
}

void can_error_tx_success(CanErrorCounters* counters) {
  if (counters->tec > 0) {
    counters->tec--;
  }
}

void can_error_tx_error(CanErrorCounters* counters, uint64_t now_ms) {
  counters->tec = (uint16_t)(counters->tec + 8u);
  if (counters->tec >= CAN_ERROR_TEC_BUS_OFF) {
    counters->tec = CAN_ERROR_TEC_BUS_OFF;
    if (counters->busoff_until_ms == 0) {
      /* First error that reaches bus-off starts the recovery sequence;
       * further errors (node is silent) do not extend the deadline. */
      counters->busoff_until_ms = now_ms + counters->recovery_ms;
    }
  }
}

void can_error_rx_error(CanErrorCounters* counters) {
  const unsigned rec = (unsigned)counters->rec + 8u;
  counters->rec = (uint16_t)(rec > CAN_ERROR_REC_MAX ? CAN_ERROR_REC_MAX : rec);
}

void can_error_rx_success(CanErrorCounters* counters) {
  if (counters->rec > 0) {
    counters->rec--;
  }
}

CanErrorState can_error_state(CanErrorCounters* counters, uint64_t now_ms) {
  if (counters->busoff_until_ms != 0) {
    if (now_ms < counters->busoff_until_ms) {
      return CAN_ERROR_BUS_OFF;
    }
    /* Recovery sequence complete: the node is error active again. */
    counters->tec = 0;
    counters->busoff_until_ms = 0;
  }
  if (counters->tec >= CAN_ERROR_TEC_PASSIVE || counters->rec >= CAN_ERROR_REC_PASSIVE) {
    return CAN_ERROR_PASSIVE;
  }
  return CAN_ERROR_ACTIVE;
}

bool can_error_is_bus_off(const CanErrorCounters* counters, uint64_t now_ms) {
  return counters->busoff_until_ms != 0 && now_ms < counters->busoff_until_ms;
}

const char* can_error_state_name(CanErrorState state) {
  switch (state) {
    case CAN_ERROR_PASSIVE:
      return "error-passive";
    case CAN_ERROR_BUS_OFF:
      return "bus-off";
    case CAN_ERROR_ACTIVE:
      break;
  }
  return "error-active";
}

CanErrorState can_error_force_bus_off(CanErrorCounters* counters, uint64_t now_ms) {
  const CanErrorState previous = can_error_state(counters, now_ms);
  counters->tec = CAN_ERROR_TEC_BUS_OFF;
  counters->busoff_until_ms = now_ms + counters->recovery_ms;
  return previous;
}

void can_error_force_recovery(CanErrorCounters* counters) {
  counters->tec = 0;
  counters->busoff_until_ms = 0;
}
