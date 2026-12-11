#ifndef IOTWIN_LIGHT_ECU_DIAG_H
#define IOTWIN_LIGHT_ECU_DIAG_H

/**
 * @file light_ecu_diag.h
 * @brief Output stage, electrical model and UDS diagnostics of the simulated light ECU
 *        (see docs/dev/diagnostics.md and docs/dev/power.md).
 *
 * The lamp output is a PowerPath: 12.6 V supply -> 3 A slow fuse -> smart high-side
 * switch with PWM (brightness) and current sense -> 21 W bulb. Injected faults change
 * that circuit, monitors turn the measured values into DTCs the way a real ECU would:
 *  - short to ground: the smart switch shuts down (restart every 100 ms)   B1001-11
 *  - open load: no current while the output is on                          B1001-13
 *  - overload (three times the power): current above 1.5 x nominal          B1001-19,
 *    the fuse blows after about two seconds                                 B1003-13
 *  - supply voltage below 10.5 V                                            B1002-16
 *
 * The fan output (E3) is a second PowerPath with an inductive motor load
 * (power_path_init_motor): commanded by SWITCH_FAN (0x203), reported by
 * FAN_STATUS (0x111) every 200 ms. A stalled rotor (injected fault
 * "fan-stall") keeps the locked rotor current until the fuse blows:
 *  - rotor stalled: speed zero while the output is on                      B1005-11
 *  - fan fuse blown                                                        B1006-13
 *
 * UDS: requests on 0x7E0 (and functional 0x7DF), responses on 0x7E8.
 * LAMP_STATUS (0x101) reports current, supply voltage, duty and flags every 200 ms.
 * SecurityAccess (0x27) is enabled with a public placeholder algorithm (secret
 * LIGHT_ECU_SECURITY_SECRET, see uds.h) and RoutineControl (0x31) offers the
 * output self-test LIGHT_ECU_ROUTINE_SELF_TEST.
 * Firmware download (34/36/37, programming session) stores the image in a RAM
 * buffer at LIGHT_ECU_DOWNLOAD_BASE; DID 0x0110 reports the bytes of the last
 * completed download. A real ECU would require SecurityAccess here and write
 * to flash; the demo keeps it short (see uds.h).
 *
 * Free of I/O and threads, unit tested on the host.
 */

#include <stdbool.h>
#include <stdint.h>

#include "can_frame.h"
#include "light_ecu.h"
#include "power_path.h"
#include "uds.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LIGHT_ECU_DIAG_REQUEST_ID 0x7E0u
#define LIGHT_ECU_DIAG_RESPONSE_ID 0x7E8u
#define LIGHT_ECU_ID_LAMP_STATUS 0x101u
#define LIGHT_ECU_ID_FAN_STATUS 0x111u
#define LIGHT_ECU_ID_SWITCH_FAN 0x203u
#define LIGHT_ECU_STATUS_PERIOD_MS 200u

/**
 * @brief RoutineControl id: passive output self-test.
 * StatusRecord (4 bytes): [0] lamp fuse intact (1) / blown (0), [1] supply voltage OK
 * (1) / below threshold (0), [2] number of DTCs currently failed, [3] fan fuse intact (1) / blown (0).
 * start (0x01) takes the snapshot, stop (0x02) discards it, requestResults (0x03) reads it.
 */
#define LIGHT_ECU_ROUTINE_SELF_TEST 0xFF01u

/**
 * @brief Fake flash region of the demo firmware download (34/36/37).
 * The image lands in a RAM buffer; DID 0x0110 reports the bytes received.
 */
#define LIGHT_ECU_DOWNLOAD_BASE 0x08000000u
#define LIGHT_ECU_DOWNLOAD_SIZE 2048u

/**
 * @brief Secret of the public placeholder security algorithm (uds.h).
 * Learning value only - on a real ECU the secret and the key algorithm stay private.
 */
#define LIGHT_ECU_SECURITY_SECRET 0x496F7477u

/** Debounce of the fan stall monitor: the rotor must stand (speed below
 *  LIGHT_ECU_FAN_STALL_SPEED with the locked rotor current) for this long
 *  before the DTC is set, so a normal start does not trigger it. */
#define LIGHT_ECU_FAN_STALL_MS 200u
#define LIGHT_ECU_FAN_STALL_SPEED 0.05

/** @name DTCs */
/**@{*/
#define LIGHT_ECU_DTC_LAMP_SHORT 0x900111u   /**< B1001-11 lamp output short to ground */
#define LIGHT_ECU_DTC_LAMP_OPEN 0x900113u    /**< B1001-13 lamp output open circuit */
#define LIGHT_ECU_DTC_OVERCURRENT 0x900119u  /**< B1001-19 lamp current above threshold */
#define LIGHT_ECU_DTC_SUPPLY_LOW 0x900216u   /**< B1002-16 supply voltage below threshold */
#define LIGHT_ECU_DTC_FUSE_BLOWN 0x900313u   /**< B1003-13 lamp fuse blown (circuit open) */
#define LIGHT_ECU_DTC_SENSOR_SIGNAL 0x900411u /**< B1004-11 ambient light sensor signal invalid */
#define LIGHT_ECU_DTC_FAN_STALL 0x900511u     /**< B1005-11 fan rotor stalled */
#define LIGHT_ECU_DTC_FAN_FUSE 0x900613u      /**< B1006-13 fan circuit fuse blown */
#define LIGHT_ECU_DTC_COUNT 8u
/**@}*/

/** @name Data identifiers (besides F186, F187, F189, F18C, F190) */
/**@{*/
#define LIGHT_ECU_DID_LAMP_OUTPUT 0x0100u    /**< 1 byte, output state (read) */
#define LIGHT_ECU_DID_SWITCH_INPUT 0x0101u   /**< 1 byte, last SWITCH_STATE (read) */
#define LIGHT_ECU_DID_CYCLE_TIME 0x0102u     /**< uint16 ms, LAMP_CMD cycle, 0 = off (read/write) */
#define LIGHT_ECU_DID_BLINK_PERIOD 0x0103u   /**< uint16 ms, 0 = not blinking (read/write) */
#define LIGHT_ECU_DID_SUPPLY_VOLTAGE 0x0104u /**< uint16 mV, measured supply (read) */
#define LIGHT_ECU_DID_LEVEL 0x0105u          /**< 1 byte, brightness 0..100 % (read/write) */
#define LIGHT_ECU_DID_CURRENT 0x0106u        /**< uint16 mA, lamp current (read) */
#define LIGHT_ECU_DID_FUSE 0x0107u           /**< blown (1 byte), heat in % of melting (1 byte) */
#define LIGHT_ECU_DID_FAN_OUTPUT 0x0108u     /**< 1 byte fan output flags (read): bit 0 on, 1 stalled,
                                                  2 fuse blown, 3 switch protected */
#define LIGHT_ECU_DID_DOWNLOADED 0x0110u     /**< uint32 bytes of the last completed download (read) */
/**@}*/

#define LIGHT_ECU_SUPPLY_NORMAL_MV 12600u
#define LIGHT_ECU_SUPPLY_LOW_MV 9800u
#define LIGHT_ECU_SUPPLY_THRESHOLD_V 10.5
#define LIGHT_ECU_OVERCURRENT_FACTOR 1.5
#define LIGHT_ECU_OVERCURRENT_MS 200u
#define LIGHT_ECU_OVERLOAD_FACTOR 3.0

/** @name LAMP_STATUS flags (data[5]) */
/**@{*/
#define LIGHT_ECU_STATUS_FUSE_BLOWN 0x01u
#define LIGHT_ECU_STATUS_OVERCURRENT 0x02u
#define LIGHT_ECU_STATUS_SHORT_SHUTDOWN 0x04u
/**@}*/

/** @name FAN_STATUS flags (data[5]) */
/**@{*/
#define LIGHT_ECU_FAN_STATUS_STALLED 0x01u
#define LIGHT_ECU_FAN_STATUS_FUSE_BLOWN 0x02u
#define LIGHT_ECU_FAN_STATUS_PROTECTED 0x04u
/**@}*/

/** @brief Injectable faults (bit mask). */
typedef enum {
  LIGHT_FAULT_LAMP_SHORT = 0x01,
  LIGHT_FAULT_LAMP_OPEN = 0x02,
  LIGHT_FAULT_SUPPLY_LOW = 0x04,
  LIGHT_FAULT_OVERLOAD = 0x08,
  LIGHT_FAULT_FAN_STALL = 0x10
} LightEcuFault;

typedef struct {
  LightEcu* ecu;
  UdsServer uds;
  UdsDtc dtcs[LIGHT_ECU_DTC_COUNT];
  PowerPath power;
  PowerReading reading;     /**< Last result of the electrical model. */
  PowerPath fan;            /**< Second output: the 12 V fan motor (E3). */
  PowerReading fan_reading; /**< Last result of the fan model. */
  bool fan_on;              /**< Fan commanded on (SWITCH_FAN). */
  uint8_t faults;           /**< Active LightEcuFault bits. */
  uint32_t resets;          /**< ECUReset requests executed. */
  uint32_t overcurrent_ms;  /**< Time the current has been above the threshold. */
  uint32_t fan_stall_ms;    /**< Time the fan rotor has stood while commanded on. */
  uint64_t last_step_ms;
  uint64_t last_status_ms;
  uint64_t last_fan_status_ms;
  bool stepped;
  const char* software_version;
  bool selftest_run;        /**< LIGHT_ECU_ROUTINE_SELF_TEST was started and not stopped. */
  uint8_t selftest_status[4]; /**< Saved statusRecord of the last self-test start. */
  uint8_t download_image[LIGHT_ECU_DOWNLOAD_SIZE]; /**< RAM image of the last download. */
  uint32_t downloaded_bytes;                       /**< Bytes of the last completed download. */
} LightEcuDiag;

/**
 * @brief Initialises diagnostics and the output stage for @p ecu.
 * @param send CAN transmit function for the UDS responses.
 * @param software_version Reported in DID F189.
 */
void light_ecu_diag_init(LightEcuDiag* diag, LightEcu* ecu, bool (*send)(void* context, const CanFrame* frame),
                         void* send_context, const char* software_version);

/** @brief Hands a received frame to the UDS server. @return true if it was a diagnostic request. */
bool light_ecu_diag_on_frame(LightEcuDiag* diag, const CanFrame* frame, uint64_t now_ms);

/**
 * @brief Runs the electrical model, the fault monitors and the UDS timers.
 * Call every control step before light_ecu_step() (it sets the output inhibit).
 */
void light_ecu_diag_step(LightEcuDiag* diag, uint64_t now_ms);

/** @brief LAMP_STATUS every LIGHT_ECU_STATUS_PERIOD_MS. @return true if @p out has to be sent. */
bool light_ecu_diag_status(LightEcuDiag* diag, uint64_t now_ms, CanFrame* out);

/** @brief Commands the fan output (SWITCH_FAN 0x203 data[0] bit 0 does the same). */
void light_ecu_diag_set_fan(LightEcuDiag* diag, bool on);

/** @brief FAN_STATUS (0x111) every LIGHT_ECU_STATUS_PERIOD_MS. @return true if @p out has to be sent. */
bool light_ecu_diag_fan_status(LightEcuDiag* diag, uint64_t now_ms, CanFrame* out);

/** @brief Replaces the fan fuse (cold, the rotor stands until the fan switches on). */
void light_ecu_diag_replace_fan_fuse(LightEcuDiag* diag);

/** @brief true while the fan stall monitor (B1005-11) reports the rotor as blocked. */
bool light_ecu_diag_fan_stalled(const LightEcuDiag* diag);

/** @brief Activates or removes an injected fault. */
void light_ecu_diag_set_fault(LightEcuDiag* diag, LightEcuFault fault, bool active);

/** @brief Puts in a new fuse. */
void light_ecu_diag_replace_fuse(LightEcuDiag* diag);

/** @brief Parses "short", "open", "supply" or "overload". */
bool light_ecu_fault_from_name(const char* name, LightEcuFault* fault);

const char* light_ecu_fault_name(LightEcuFault fault);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_LIGHT_ECU_DIAG_H */
