#ifndef IOTWIN_UDS_H
#define IOTWIN_UDS_H

/**
 * @file uds.h
 * @brief Unified Diagnostic Services (ISO 14229-1) server on top of ISO-TP.
 *
 * Supported services (requests without the transport header):
 *
 *   10 ss        DiagnosticSessionControl   default (01), programming (02) and extended (03)
 *                                          session
 *   11 rr        ECUReset                   hard (01) and soft (03) reset via callback
 *   14 gg gg gg  ClearDiagnosticInformation all DTCs (FFFFFF) or a single DTC
 *   19 01 mm     ReadDTCInformation         number of DTCs matching a status mask
 *   19 02 mm                                DTCs matching a status mask
 *   19 0A                                   all supported DTCs
 *   22 dd dd ..  ReadDataByIdentifier       up to UDS_MAX_DIDS_PER_REQUEST identifiers
 *   27 ss ..     SecurityAccess             odd ss = requestSeed, even ss = sendKey;
 *                                           extended session only, lockout after too
 *                                           many failed keys (see below)
 *   2E dd dd ..  WriteDataByIdentifier      extended session only
 *   31 ss rr rr  RoutineControl             start (01), stop (02), requestResults (03);
 *                                           extended session only
 *   34 ff aa.. ss..  RequestDownload        programming session: start of a firmware
 *                                           download (data format, address, size)
 *   36 nn dd dd  TransferData               one block of the download
 *   37           RequestTransferExit        finishes the download
 *   3E 00        TesterPresent              keeps a non-default session alive
 *
 * SecurityAccess (ISO 14229-1 clause 9.2.4): the application supplies a seed and a
 * key check through the security_seed/security_key handlers, or the server uses the
 * built-in placeholder algorithm (public, documented in uds.h, driven by
 * UdsServerConfig.security_secret) - a learning ECU, not a security product.
 * Seed and key use paired sub-functions (requestSeed odd: 27 01/03/05..., sendKey
 * even: 27 02/04/06... = seed + 1). requestSeed answers 67 ss <seed>; sendKey
 * answers 67 ss once the key matched (the positive response echoes the received
 * sub-function, and uds_server_security_level() reports the odd seed level).
 * A wrong key counts up; after security_max_attempts failures the server locks out
 * for security_delay_ms (NRC exceededNumberOfAttempts, then requiredTimeDelayNotExpired
 * until the delay passes). The unlocked level is lost when the session leaves the
 * extended one (switch back or S3 timeout). RoutineControl runs application routines
 * by id (31 01 rr rr -> 71 01 rr rr <statusRecord>); statusRecord is up to
 * UDS_MAX_ROUTINE_STATUS bytes.
 *
 * Firmware download (ISO 14229-1 clause 9.4): programming session only (10 02).
 * RequestDownload (34 <dataFormatIdentifier> <memoryAddress> <memorySize>) declares
 * the target; its positive response 74 <maxNumberOfBlockLength> names the largest
 * TransferData message the server accepts - service id, block sequence counter and
 * data together, so one block carries maxNumberOfBlockLength - 2 data bytes.
 * TransferData (36 <seq> <data...>) sends the blocks; the counter starts at 0x00
 * and wraps 0xFF -> 0x00, a wrong counter is answered with
 * wrongBlockSequenceCounter (0x73) and an overlong block with incorrectLength.
 * RequestTransferExit (37) finishes; it only succeeds when every declared byte
 * arrived. The server tracks the sequence counter and the byte count itself; the
 * application stores the data through the download_begin / download_write /
 * download_exit handlers (all NULL = accept and discard, a learning ECU).
 * Outside the programming session the three services are answered with 7F
 * (serviceNotSupportedInActiveSession, suppressed on functional requests);
 * download_max_size = 0 disables them even in the programming session (NRC 11).
 * Leaving the programming session aborts an in-progress download. A fresh
 * RequestDownload restarts: an interrupted download is overwritten, not continued.
 *
 * The suppressPosRspMsgIndicationBit (0x80 in the sub-function) is honoured
 * for 10, 11 and 3E. Requests arrive physically (request_id, ISO-TP, up to
 * UDS_MAX_REQUEST bytes) or functionally (functional_id, single frames only);
 * for functional requests the NRCs 11, 12, 31, 7E and 7F are not sent.
 * Without a request for s3_ms the server falls back to the default session.
 *
 * Data identifiers and resets are handled by the application through
 * callbacks; DTCs live in an array owned by the application and are updated
 * with uds_dtc_report(). Portable C without heap use (host and firmware).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "can_frame.h"
#include "isotp.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @name Service identifiers */
/**@{*/
#define UDS_SID_DIAGNOSTIC_SESSION_CONTROL 0x10u
#define UDS_SID_ECU_RESET 0x11u
#define UDS_SID_CLEAR_DIAGNOSTIC_INFORMATION 0x14u
#define UDS_SID_READ_DTC_INFORMATION 0x19u
#define UDS_SID_READ_DATA_BY_IDENTIFIER 0x22u
#define UDS_SID_SECURITY_ACCESS 0x27u
#define UDS_SID_ROUTINE_CONTROL 0x31u
#define UDS_SID_WRITE_DATA_BY_IDENTIFIER 0x2Eu
#define UDS_SID_REQUEST_DOWNLOAD 0x34u
#define UDS_SID_TRANSFER_DATA 0x36u
#define UDS_SID_REQUEST_TRANSFER_EXIT 0x37u
#define UDS_SID_TESTER_PRESENT 0x3Eu
#define UDS_SID_NEGATIVE_RESPONSE 0x7Fu
#define UDS_POSITIVE_RESPONSE_OFFSET 0x40u
#define UDS_SUPPRESS_POSITIVE_RESPONSE 0x80u
/**@}*/

/** @name Negative response codes */
/**@{*/
#define UDS_NRC_GENERAL_REJECT 0x10u
#define UDS_NRC_SERVICE_NOT_SUPPORTED 0x11u
#define UDS_NRC_SUBFUNCTION_NOT_SUPPORTED 0x12u
#define UDS_NRC_INCORRECT_LENGTH 0x13u
#define UDS_NRC_RESPONSE_TOO_LONG 0x14u
#define UDS_NRC_BUSY_REPEAT_REQUEST 0x21u
#define UDS_NRC_CONDITIONS_NOT_CORRECT 0x22u
#define UDS_NRC_REQUEST_SEQUENCE_ERROR 0x24u
#define UDS_NRC_REQUEST_OUT_OF_RANGE 0x31u
#define UDS_NRC_SECURITY_ACCESS_DENIED 0x33u
#define UDS_NRC_INVALID_KEY 0x35u
#define UDS_NRC_EXCEEDED_NUMBER_OF_ATTEMPTS 0x36u
#define UDS_NRC_REQUIRED_TIME_DELAY_NOT_EXPIRED 0x37u
#define UDS_NRC_GENERAL_PROGRAMMING_FAILURE 0x72u
#define UDS_NRC_WRONG_BLOCK_SEQUENCE_COUNTER 0x73u
#define UDS_NRC_RESPONSE_PENDING 0x78u
#define UDS_NRC_SUBFUNCTION_NOT_SUPPORTED_IN_SESSION 0x7Eu
#define UDS_NRC_SERVICE_NOT_SUPPORTED_IN_SESSION 0x7Fu
/**@}*/

/** @brief Diagnostic sessions. */
typedef enum {
  UDS_SESSION_DEFAULT = 0x01,
  UDS_SESSION_PROGRAMMING = 0x02,
  UDS_SESSION_EXTENDED = 0x03
} UdsSession;

/** @name ECUReset types */
/**@{*/
#define UDS_RESET_HARD 0x01u
#define UDS_RESET_SOFT 0x03u
/**@}*/

/** @name DTC status bits (ISO 14229-1 annex D) */
/**@{*/
#define UDS_DTC_TEST_FAILED 0x01u
#define UDS_DTC_TEST_FAILED_THIS_CYCLE 0x02u
#define UDS_DTC_PENDING 0x04u
#define UDS_DTC_CONFIRMED 0x08u
#define UDS_DTC_NOT_COMPLETED_SINCE_CLEAR 0x10u
#define UDS_DTC_FAILED_SINCE_CLEAR 0x20u
#define UDS_DTC_NOT_COMPLETED_THIS_CYCLE 0x40u
#define UDS_DTC_WARNING_INDICATOR 0x80u
/** Status bits this implementation maintains. */
#define UDS_DTC_STATUS_AVAILABILITY 0x7Fu
/** DTCFormatIdentifier ISO_14229-1_DTCFormat. */
#define UDS_DTC_FORMAT_ISO14229 0x01u
/**@}*/

/** @name Standard data identifiers */
/**@{*/
#define UDS_DID_ACTIVE_SESSION 0xF186u
#define UDS_DID_SPARE_PART_NUMBER 0xF187u
#define UDS_DID_SOFTWARE_VERSION 0xF189u
#define UDS_DID_SERIAL_NUMBER 0xF18Cu
#define UDS_DID_VIN 0xF190u
/**@}*/

/** @brief Functional (broadcast) request id of IoTwin, as in OBD. */
#define UDS_FUNCTIONAL_ID 0x7DFu

#define UDS_MAX_REQUEST 256u
#define UDS_MAX_RESPONSE 512u
#define UDS_MAX_DIDS_PER_REQUEST 8u
#define UDS_MAX_SEED 8u
#define UDS_MAX_ROUTINE_STATUS 32u
/** Largest TransferData message (SID + sequence counter + data) reported in the
 *  74 response when config.download_max_block is 0. */
#define UDS_DOWNLOAD_DEFAULT_MAX_BLOCK 64u
/** Failed security keys before the lockout kicks in (config override). */
#define UDS_SECURITY_DEFAULT_MAX_ATTEMPTS 3u
/** Lockout time after too many failed keys, ms (config override). */
#define UDS_SECURITY_DEFAULT_DELAY_MS 10000u
#define UDS_DEFAULT_P2_MS 50u
#define UDS_DEFAULT_P2_STAR_MS 5000u
#define UDS_DEFAULT_S3_MS 5000u

/** @brief One diagnostic trouble code: 24-bit code and status byte. */
typedef struct {
  uint32_t code;
  uint8_t status;
} UdsDtc;

/** @brief Application callbacks. All are optional. */
typedef struct {
  /**
   * @brief Reads a data identifier into @p out.
   * @return Number of bytes written, or the negated NRC (e.g. -UDS_NRC_REQUEST_OUT_OF_RANGE
   *         for an unknown identifier, -UDS_NRC_RESPONSE_TOO_LONG if @p capacity is too small).
   */
  int (*read_did)(void* context, uint16_t did, uint8_t* out, size_t capacity);
  /**
   * @brief Writes a data identifier (only called in the extended session).
   * @return 0 on success or the NRC. NULL = WriteDataByIdentifier not supported.
   */
  uint8_t (*write_did)(void* context, uint16_t did, const uint8_t* data, size_t length);
  /** @brief ECUReset, called once the positive response has been transmitted. */
  void (*reset)(void* context, uint8_t reset_type);
  /** @brief The active session changed (request or S3 timeout). */
  void (*session_changed)(void* context, UdsSession session);
  /**
   * @brief SecurityAccess requestSeed: writes the seed for @p level into @p out.
   * @return Seed length (1..UDS_MAX_SEED), or the negated NRC (e.g.
   *         -UDS_NRC_SUBFUNCTION_NOT_SUPPORTED for an unknown level).
   * NULL = use the built-in placeholder algorithm (config.security_secret).
   */
  int (*security_seed)(void* context, uint8_t level, uint8_t* out, size_t capacity);
  /**
   * @brief SecurityAccess sendKey: checks the key for @p level (the received
   *        even sub-function; the matching requestSeed used @p level - 1).
   * @return 0 = key accepted (server unlocks the level), otherwise the NRC
   *         (usually UDS_NRC_INVALID_KEY).
   * NULL = compare against the built-in placeholder key.
   */
  uint8_t (*security_key)(void* context, uint8_t level, const uint8_t* key, size_t length);
  /**
   * @brief RoutineControl: runs an application routine.
   * @param subfunction 1 = start, 2 = stop, 3 = requestResults
   * @param routine_id  two-byte identifier from the request
   * @param input       optionRecord bytes after the routine id (may be empty)
   * @param status      statusRecord bytes written into this buffer
   * @return Number of statusRecord bytes written (0..UDS_MAX_ROUTINE_STATUS), or the
   *         negated NRC (e.g. -UDS_NRC_REQUEST_OUT_OF_RANGE for an unknown id).
   * NULL = RoutineControl not supported.
   */
  int (*routine_control)(void* context, uint8_t subfunction, uint16_t routine_id, const uint8_t* input,
                         size_t input_length, uint8_t* status, size_t capacity);
  /**
   * @brief RequestDownload (0x34) accepted: the ECU is ready for a download.
   * @param address target memory address from the request
   * @param size    total number of bytes the tester will send
   * @return 0 = start the download, otherwise the NRC (e.g.
   *         UDS_NRC_GENERAL_PROGRAMMING_FAILURE). NULL = always allowed within
   *         download_max_size.
   */
  uint8_t (*download_begin)(void* context, uint32_t address, uint32_t size);
  /**
   * @brief TransferData (0x36): one data block of the download.
   * @param address target address of this block (download address + offset)
   * @param data    the block's bytes
   * @return 0 = block accepted, otherwise the NRC (e.g.
   *         UDS_NRC_GENERAL_PROGRAMMING_FAILURE for an address outside the
   *         allowed region). NULL = accept and discard (learning ECU).
   */
  uint8_t (*download_write)(void* context, uint32_t address, const uint8_t* data, size_t length);
  /**
   * @brief RequestTransferExit (0x37): every declared byte has arrived.
   * @param total_bytes number of bytes received (equals the declared size)
   * @return 0 = download finished, otherwise the NRC. NULL = always finish.
   */
  uint8_t (*download_exit)(void* context, uint32_t total_bytes);
  void* context;
} UdsServerHandlers;

/** @brief Server configuration. */
typedef struct {
  uint32_t request_id;    /**< Physical request id (tester -> server). */
  uint32_t response_id;   /**< Response id (server -> tester). */
  uint32_t functional_id; /**< Functional request id, 0 = not used. */
  bool extended_id;
  uint16_t p2_ms;         /**< Reported in the session response. */
  uint16_t p2_star_ms;    /**< Reported in the session response (10 ms resolution). */
  uint32_t s3_ms;         /**< Session timeout without requests. */
  bool (*send)(void* context, const CanFrame* frame); /**< CAN driver, false = queue full. */
  void* send_context;
  bool security_enabled;      /**< 0x27 supported at all (false = NRC serviceNotSupported). */
  uint32_t security_secret;   /**< Secret of the built-in placeholder seed/key algorithm. */
  uint8_t security_max_attempts; /**< Failed keys before lockout, 0 = UDS_SECURITY_DEFAULT_MAX_ATTEMPTS. */
  uint32_t security_delay_ms;    /**< Lockout duration in ms, 0 = UDS_SECURITY_DEFAULT_DELAY_MS. */
  uint32_t download_max_size;    /**< Largest download in bytes, 0 = 34/36/37 not supported. */
  uint8_t download_max_block;    /**< maxNumberOfBlockLength in the 74 response (SID + sequence
                                      counter + data bytes), 0 = UDS_DOWNLOAD_DEFAULT_MAX_BLOCK. */
  UdsServerHandlers handlers;
  UdsDtc* dtcs;           /**< Application owned DTC table (may be NULL). */
  size_t dtc_count;
} UdsServerConfig;

/** @brief Server state. */
typedef struct {
  UdsServerConfig config;
  IsoTpLink link;
  uint8_t request[UDS_MAX_REQUEST];
  uint8_t response[UDS_MAX_RESPONSE];
  UdsSession session;
  uint64_t last_request_us;
  bool reset_pending;
  uint8_t reset_type;
  uint32_t requests;           /**< Requests processed. */
  uint32_t negative_responses; /**< Negative responses sent. */
  uint8_t security_level;      /**< Unlocked security level (odd seed sub-function), 0 = locked. */
  uint8_t security_seed_level; /**< Odd level the pending seed was issued for (sendKey uses level + 1). */
  uint8_t security_seed[UDS_MAX_SEED];
  uint8_t security_seed_length;
  bool security_seed_pending; /**< A requestSeed waits for its sendKey. */
  uint8_t security_attempts;  /**< Failed keys since the last seed request or unlock. */
  uint64_t security_lockout_us; /**< Until when failed keys are blocked, 0 = not locked. */
  bool download_active;       /**< A RequestDownload is in progress. */
  uint32_t download_address;  /**< Target address of the first block. */
  uint32_t download_size;     /**< Total bytes the download declares. */
  uint32_t download_bytes;    /**< Bytes received so far. */
  uint8_t download_max_block; /**< Reported maxNumberOfBlockLength (SID + seq + data). */
  uint8_t download_seq;       /**< Next expected block sequence counter. */
} UdsServer;

/** @brief Defaults: functional id 0x7DF, P2 50 ms, P2* 5 s, S3 5 s, standard ids. */
void uds_server_default_config(UdsServerConfig* config, uint32_t request_id, uint32_t response_id);

void uds_server_init(UdsServer* server, const UdsServerConfig* config);

/**
 * @brief Hands a received CAN frame to the server.
 * @return true if the frame was addressed to the server (physical or functional).
 */
bool uds_server_on_frame(UdsServer* server, const CanFrame* frame, uint64_t now_us);

/** @brief Drives ISO-TP, executes pending resets and checks the S3 timeout. */
void uds_server_poll(UdsServer* server, uint64_t now_us);

/**
 * @brief Processes one request without transport (used internally, public for tests).
 * @return Length of the response in @p response, 0 = no response (suppressed).
 */
size_t uds_server_process(UdsServer* server, const uint8_t* request, size_t length, bool functional,
                          uint8_t* response, size_t capacity, uint64_t now_us);

UdsSession uds_server_session(const UdsServer* server);

/** @brief Unlocked security level - the odd seed sub-function of the unlocked
 *  seed/key pair (0 = locked). */
uint8_t uds_server_security_level(const UdsServer* server);

/**
 * @brief Built-in placeholder seed: four bytes from a xorshift32 stream seeded with
 * @p secret mixed with @p level. The algorithm is public on purpose - a real ECU
 * keeps its key algorithm secret, this one exists so the protocol flow can be
 * learned and tested without a private algorithm.
 * @return 4, or 0 if @p capacity < 4.
 */
size_t uds_security_default_seed(uint32_t secret, uint8_t level, uint8_t* out, size_t capacity);

/** @brief Built-in placeholder key for @p seed (inverse of uds_security_default_seed). */
size_t uds_security_default_key(uint32_t secret, uint8_t level, const uint8_t* seed, size_t seed_length,
                                uint8_t* out, size_t capacity);

/** @brief Initial DTC: test not completed since clear and this cycle (status 0x50). */
void uds_dtc_init(UdsDtc* dtc, uint32_t code);

/** @brief Result of a monitor: updates the status bits for a failed or passed test. */
void uds_dtc_report(UdsDtc* dtc, bool failed);

/** @brief New operation cycle (e.g. after a reset): clears the "this cycle" results. */
void uds_dtc_start_operation_cycle(UdsDtc* dtc);

/** @brief DTC of the server's table with the given code, NULL if unknown. */
UdsDtc* uds_server_find_dtc(UdsServer* server, uint32_t code);

/** @name Text helpers (testers, logging) */
/**@{*/
const char* uds_service_name(uint8_t sid);
const char* uds_nrc_name(uint8_t nrc);
const char* uds_session_name(uint8_t session);
/** @brief Formats a DTC like "B1001-11"; @p capacity must be at least 9. */
void uds_format_dtc(uint32_t code, char* out, size_t capacity);
/** @brief Parses "B1001-11", "B1001" (failure type 00) or 6 hex digits ("900111"). */
bool uds_parse_dtc(const char* text, uint32_t* code);
/**@}*/

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_UDS_H */
