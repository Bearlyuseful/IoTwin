# Test Plan: Origin-Based Light Coloring

## Test Setup

### Hardware Requirements
- Unreal Engine 5 installed
- IoTwin project loaded in Unreal Editor

### Software Requirements
- Visual Studio with Unreal Engine plugin
- Unreal Engine 5 Editor

## Test Cases

### Test Case 1: Default Behavior (Nucleo Board)
**Objective:** Verify that lamps show green when turned on via Nucleo board (default origin).

**Steps:**
1. Open the IoTwin project in Unreal Editor
2. Place a WallSwitchActor and a LampActor in the level
3. Connect the lamp to power through a PowerSourceActor
4. Ensure the WallSwitchActor has Origin = 0x01 (default)
5. Click on the WallSwitchActor to turn it ON
6. Observe the lamp color

**Expected Result:**
- Lamp should turn green when powered ON
- CAN bus monitor should show byte 2 = 0x01 in frame ID 0x200

### Test Case 2: Shortcut Trigger (Blue Color)
**Objective:** Verify that lamps show blue when turned on via shortcuts.

**Steps:**
1. Place a second WallSwitchActor in the level
2. Set its Origin property to 0x02
3. Connect it to another LampActor
4. Click on this WallSwitchActor to turn it ON
5. Observe the lamp color

**Expected Result:**
- Lamp should turn blue when powered ON
- CAN bus monitor should show byte 2 = 0x02 in frame ID 0x200

### Test Case 3: OFF State (Red Color)
**Objective:** Verify that lamps show red when turned OFF.

**Steps:**
1. Click on any WallSwitchActor to turn it OFF
2. Observe the lamp color

**Expected Result:**
- Lamp should turn red when powered OFF
- This applies regardless of origin value

### Test Case 4: Multiple Switches with Different Origins
**Objective:** Verify that multiple lamps can show different colors based on their switch origins.

**Steps:**
1. Place three WallSwitchActors with different origin values:
   - Switch A: Origin = 0x01 (Nucleo)
   - Switch B: Origin = 0x02 (Shortcuts)
   - Switch C: Origin = 0x03 (Unknown/Other)
2. Connect each to a separate LampActor
3. Turn all switches ON
4. Observe the lamp colors

**Expected Result:**
- Lamp A should be green
- Lamp B should be blue
- Lamp C should be white (default color)

## Verification Steps

### CAN Bus Monitoring
1. Open the CAN bus monitor in Unreal Editor
2. Filter for frame ID 0x200
3. Verify that:
   - Byte 0 contains the switch state bit
   - Byte 2 contains the origin value
   - Both values are transmitted together

### Color Verification
1. Use the color picker in Unreal Editor to verify exact RGB values
2. Ensure colors match the specified defaults:
   - Green: R=51, G=255, B=51 (approximately)
   - Blue: R=51, G=51, B=255 (approximately)
   - Red: R=204, G=0, B=0 (approximately for OFF state)

## Troubleshooting

### Issue: Lamp color not changing
**Possible Causes:**
- OriginSignal component not properly configured
- CAN bus not connected in the simulation
- Lamp not receiving power through electrical system

**Solutions:**
1. Verify OriginSignal is configured for ID 0x200, byte index 2
2. Check that IoTwinBusSubsystem is active
3. Ensure electrical connections are complete

### Issue: Wrong color displayed
**Possible Causes:**
- Incorrect origin value set
- Color properties not properly initialized
- Material not using the "Color" parameter

**Solutions:**
1. Verify Origin property on WallSwitchActor
2. Check LampActor color properties in Details panel
3. Ensure bulb material uses the Color vector parameter

## Expected Output

After successful implementation, the system should:
1. Transmit switch state and origin together in CAN frame 0x200
2. Display different colors based on origin value:
   - Green for Nucleo-triggered ON state (0x01)
   - Blue for shortcut-triggered ON state (0x02)
   - Red for OFF state
3. Maintain backward compatibility with existing setups
