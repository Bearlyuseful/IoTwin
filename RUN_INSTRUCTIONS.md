# Running IoTwin Visualizer

## Quick Start (After Building)

### Method 1: Using the Batch File (Recommended)

1. Open Command Prompt
2. Navigate to: `F:\IoTwin\tools\release`
3. Run: `start-demo.bat`

This will start:
- IoTwin Bus (CAN bus simulator)
- CAN-Sim (light ECU simulator)  
- Visualizer (Unreal Engine application)

### Method 2: Manual Start

If you prefer to start components individually:

1. **Start the CAN Bus:**
   ```bash
   iotwin-bus.exe --log-frames
   ```

2. **Start the Light ECU Simulator:**
   ```bash
   can_sim.exe
   ```

3. **Start the Visualizer:**
   ```bash
   IoTwin.exe -windowed -ResX=1600 -ResY=900
   ```

## Controls in the Visualizer

### Basic Controls:
- **SPACE**: Toggle wall switch on/off
- **Mouse Wheel**: Dim/brighten lamp
- **TAB**: Show/hide electrical schematic
- **F**: Create short circuit at lamp (breaker F1 trips)
- **R**: Reset breaker

### Testing Origin-Based Coloring:

To test the new origin-based coloring feature:

1. **Place multiple WallSwitchActors** in your scene
2. **Set different Origin values:**
   - Set one to `0x01` (Nucleo board)
   - Set another to `0x02` (Shortcuts)
3. **Toggle each switch** - lamps should show:
   - Green when triggered by Nucleo (origin 0x01)
   - Blue when triggered by shortcuts (origin 0x02)
   - Red when OFF

## Hardware Testing (NUCLEO Board)

If you have a NUCLEO-G0B1RE board:

```bash
start-demo-hardware.bat COM5 [loopback|normal]
```

- Replace `COM5` with your actual COM port
- The blue user button B1 on the NUCLEO will act as the wall switch
- Green LED LD4 shows the lamp command state

## Troubleshooting

### "Executable not found" errors:
This means the project needs to be built first. Run:
```bash
msbuild F:\IoTwin\src\ue\IoTwin.sln /p:Configuration=Development /p:Platform=Win64
```

Or use Unreal Engine's build system.

### Visualizer doesn't start:
- Ensure all dependencies are installed
- Check that the .uproject file is valid
- Try running from Unreal Editor directly

### CAN bus not connecting:
- Verify all components are started in order (bus first, then simulators)
- Check port 127.0.0.1 is available
- Look for error messages in the console output

## Expected Output

After successful startup, you should see:
1. **IoTwin Bus window** - showing CAN frame traffic
2. **IoTwin CAN-Sim window** - accepting commands like "lamp on", "dim 50"
3. **Visualizer window** - showing the 3D scene with wall switch and lamp

Type `help` in the CAN-Sim window for available commands.
