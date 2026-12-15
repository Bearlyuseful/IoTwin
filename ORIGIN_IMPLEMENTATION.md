# Origin-Based Light Coloring Implementation

## Overview
This implementation adds origin-based light coloring to the IoTwin visualizer, allowing lights to change color based on the source of switch events (Nucleo board button press vs shortcuts).

## Changes Made

### 1. New Component: CanByteSignalComponent
**Files:**
- `visualizer/Source/IoTwin/Bus/CanByteSignalComponent.h`
- `visualizer/Source/IoTwin/Bus/CanByteSignalComponent.cpp`

**Purpose:** Extends the existing CAN signal system to handle full bytes instead of just single bits.

**Key Features:**
- Transmit mode: Sets a specific byte in the CAN frame and sends it on the bus
- Receive mode: Reads a specific byte from incoming frames and fires OnValueChanged event
- Supports periodic retransmission for transmit signals
- Compatible with existing CAN infrastructure

### 2. WallSwitchActor Updates
**Files:**
- `visualizer/Source/IoTwin/Systems/WallSwitchActor.h`
- `visualizer/Source/IoTwin/Systems/WallSwitchActor.cpp`

**Changes:**
1. Added `Origin` property (uint8) to store the event origin
   - Default value: 0x01 (Nucleo board)
   - Can be set to 0x02 for shortcut-triggered events

2. Added `OriginSignal` component (UCanByteSignalComponent)
   - Transmits on CAN ID 0x200, byte index 2
   - Sends the origin value whenever the switch state changes

3. Updated `SetSwitchOn()` to transmit both state and origin

### 3. LampActor Updates
**Files:**
- `visualizer/Source/IoTwin/Systems/LampActor.h`
- `visualizer/Source/IoTwin/Systems/LampActor.cpp`

**Changes:**
1. Added `OriginSignal` component (UCanByteSignalComponent)
   - Receives on CAN ID 0x200, byte index 2
   - Fires HandleOriginChanged when origin value changes

2. Added color properties:
   - `NucleoOnColor`: Green (default: FLinearColor(0.2f, 1.0f, 0.2f))
   - `ShortcutOnColor`: Blue (default: FLinearColor(0.2f, 0.2f, 1.0f))

3. Updated `HandlePoweredChanged()` to use origin-based coloring:
   - OFF state: Red (BulbOffColor)
   - ON with Nucleo origin (0x01): Green (NucleoOnColor)
   - ON with Shortcut origin (0x02): Blue (ShortcutOnColor)
   - ON with unknown origin: White (BulbOnColor, default)

4. Added `HandleOriginChanged()` to update bulb color when origin changes

## CAN Frame Structure

The implementation uses the following CAN frame structure:
- **ID:** 0x200 (Wall Switch)
- **Data Bytes:**
  - Byte 0: Switch state bit 0 (0x01 = ON, 0x00 = OFF)
  - Byte 1: Reserved
  - Byte 2: Origin (0x01 = Nucleo board, 0x02 = Shortcuts)
  - Bytes 3-7: Reserved

## Usage Examples

### Setting Origin in Blueprints
To set the origin for a WallSwitchActor:
1. Select the WallSwitchActor in the level
2. In the Details panel, find the "Origin" property under "Switch"
3. Set to 0x01 for Nucleo board or 0x02 for shortcuts

### Accessing Origin in Blueprints
To read the origin in a LampActor:
1. Call `GetValue()` on the OriginSignal component
2. Compare against 0x01 (Nucleo) or 0x02 (Shortcuts)

## Testing

The implementation can be tested by:
1. Creating two WallSwitchActors with different origin values
2. Observing that lamps connected to them show different colors when turned on
3. Verifying through the CAN bus monitor that byte 2 contains the correct origin value

## Backward Compatibility

The changes are backward compatible:
- Existing code using CanSignalComponent continues to work unchanged
- The new CanByteSignalComponent follows the same patterns as CanSignalComponent
- Default origin value (0x01) ensures existing setups continue to function
