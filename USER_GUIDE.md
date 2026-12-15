# User Guide: Origin-Based Light Coloring

## Overview
This guide explains how to use the origin-based light coloring feature in the IoTwin visualizer.

## Prerequisites
- Unreal Engine 5 installed
- IoTwin project loaded
- Basic familiarity with Unreal Editor and Blueprints

## Using Origin-Based Light Coloring

### Method 1: Setting Origin via Details Panel (Recommended)

**Steps:**
1. Open your level in Unreal Editor
2. Select a WallSwitchActor in the scene
3. In the **Details** panel, find the **Switch** category
4. Locate the **Origin** property
5. Set the value:
   - `0x01` for Nucleo board events (default)
   - `0x02` for shortcut-triggered events
6. Repeat for other WallSwitchActors as needed

**Result:**
- When you click the switch, connected lamps will show different colors based on the origin value
- Green for Nucleo-triggered events (0x01)
- Blue for shortcut-triggered events (0x02)

### Method 2: Setting Origin via Blueprints

**Steps:**
1. Create or open a Blueprint that inherits from WallSwitchActor
2. In the Blueprint editor, select the WallSwitchActor
3. In the **Details** panel, set the **Origin** property as desired
4. Save the Blueprint
5. Place instances in your level

### Method 3: Dynamic Origin Setting (Advanced)

For applications where origin changes at runtime:

```blueprint
// In a custom event or function
Set WallSwitchActor's Origin variable to desired value (0x01 or 0x02)
Call "Set Switch On" node to trigger the state change with new origin
```

## Customizing Lamp Colors

You can customize the colors displayed for each origin:

**Steps:**
1. Select a LampActor in your scene
2. In the **Details** panel, find the **Lamp** category
3. Adjust these properties:
   - **BulbOnColor**: Default color when ON (used if origin is unknown)
   - **NucleoOnColor**: Color for Nucleo-triggered events (default: green)
   - **ShortcutOnColor**: Color for shortcut-triggered events (default: blue)
   - **BulbOffColor**: Color when OFF (default: red)

**Example Customization:**
- Set NucleoOnColor to pure green: R=0, G=255, B=0
- Set ShortcutOnColor to bright blue: R=0, G=128, B=255
- Set BulbOffColor to dark red: R=128, G=0, B=0

## Monitoring CAN Traffic

To verify the origin byte is being transmitted:

**Steps:**
1. Open the **Output Log** in Unreal Editor (Window > Developer Tools > Output Log)
2. Filter for "IoTwinBus" messages
3. Look for lines showing CAN frame transmissions
4. Verify that frame ID 0x200 contains:
   - Byte 0: Switch state bit
   - Byte 2: Origin value (0x01 or 0x02)

## Troubleshooting

### Issue: Lamp color not changing
**Possible causes and solutions:**

1. **OriginSignal not configured**
   - Verify OriginSignal component exists on WallSwitchActor
   - Check it's configured for ID 0x200, byte index 2

2. **CAN bus not connected**
   - Ensure IoTwinBusSubsystem is active in your level
   - Check that the simulation is running

3. **Electrical connections missing**
   - Verify lamp is connected to power source through electrical system
   - Check that PowerSourceActor is properly configured

4. **Wrong origin value**
   - Confirm Origin property is set correctly (0x01 or 0x02)
   - Check for typos in Blueprint assignments

### Issue: Wrong color displayed
**Possible causes and solutions:**

1. **Color properties not set**
   - Verify NucleoOnColor and ShortcutOnColor are configured on LampActor
   - Check default values if properties are unset

2. **Material issue**
   - Ensure bulb material uses the "Color" vector parameter
   - Verify material is properly assigned to Bulb component

3. **Origin value not received**
   - Check CAN bus monitor for correct origin byte transmission
   - Verify OriginSignal on LampActor is receiving updates

## Best Practices

1. **Consistent Origins:** Use the same origin value for all switches of the same type (all Nucleo-triggered switches use 0x01, all shortcut-triggered use 0x02)

2. **Color Contrast:** Choose colors that are easily distinguishable in your scene (avoid similar hues)

3. **Documentation:** Add comments to your level or Blueprints explaining which origin values are used for different switch types

4. **Testing:** Test with both origin values before finalizing your scene to ensure colors are visible and meaningful

## Example Use Case

**Scenario:** Simulating a smart home with different lighting control methods

1. **Nucleo Board Switches (0x01):** Physical wall switches connected to Nucleo boards
   - Origin: 0x01
   - Color when ON: Green (natural light simulation)

2. **Voice Command Switches (0x02):** Virtual switches triggered by voice commands
   - Origin: 0x02
   - Color when ON: Blue (digital/tech feel)

3. **Manual Override Switches:** Emergency or override switches
   - Origin: 0x03 (or any other value)
   - Color when ON: White (neutral/override indicator)

**Result:** At a glance, you can see which lighting controls are active and how they were triggered!

## Technical Details

### CAN Frame Format
```
ID: 0x200 (Wall Switch)
Data: [state_bit, 0x00, origin, 0x00, 0x00, 0x00, 0x00, 0x00]
- state_bit: 0x01 = ON, 0x00 = OFF
- origin: 0x01 = Nucleo, 0x02 = Shortcuts
```

### Color Mapping
| Origin Value | Display Color | Meaning |
|--------------|---------------|---------|
| Any          | Red           | Switch is OFF |
| 0x01         | Green         | Nucleo board triggered |
| 0x02         | Blue          | Shortcut triggered |
| Other        | White         | Unknown/Other source |

## Support

For issues or questions:
1. Check this user guide first
2. Review the implementation documentation (ORIGIN_IMPLEMENTATION.md)
3. Test with simple scenes to isolate the issue
4. Verify CAN bus connectivity and electrical connections
