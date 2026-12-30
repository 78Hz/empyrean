# Empyrean

An algorithmic and convolution reverb as VST3, CLAP and LV2 plug-in and as standalone application, for Windows and Linux. The source is written to build on macOS too, but that has not been tested yet.

![The editor](Docs/editor.png)

## What it does

**Two engines, one set of controls.** The algorithm and the impulse response can each run alone, blend in parallel, or run in series with the response feeding the algorithm.

- **Decay time EQ.** Six bands set how long each part of the spectrum rings, from 25 % to 400 %. It works on the algorithm and on impulse responses.
- **Output EQ.** Six bands: bell, shelves, 24 dB/oct cuts, notch. No cramping near Nyquist.
- **Five styles:** Hall, Room, Chamber, Plate, Vintage. Space, distance, character and thickness move continuously, without clicks.
- **Impulse responses:** WAV, AIFF, FLAC and Ogg; mono, stereo, and four-channel true stereo (LL, LR, RL, RR); up to 15 seconds. Trim, reverse, size, decay and attack. None are included.
- **Match** analyses a response and sets up the algorithm to imitate its decay times, tone and pre-delay.
- **Ducking, gate, freeze, shimmer,** tempo sync for pre-delay and gate hold.
- Presets, undo, A/B comparison, resizable interface. The impulse response is stored inside the session.
- **No latency** in any mode.

## Using the display

| Action | Effect |
| --- | --- |
| Double-click empty space | Add a point to the curve chosen at the top left |
| Drag a point | Change frequency and amount; hold Shift for fine control |
| Mouse wheel over a point | Change its width |
| Double-click a point | Reset its amount |
| Right-click a point | Shape, reset, remove |

Blue is always decay time, amber is always the output EQ, violet is always the impulse response. Drop an audio file anywhere on the window to load it.

## Building

Requires CMake 3.22 and a C++20 compiler (GCC 11, Clang 14, Xcode 14, Visual Studio 2022, or later). Dependencies are downloaded at pinned revisions.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The results are in `build/Empyrean_artefacts/Release`. Add `-DEMPYREAN_COPY_PLUGIN=ON` to install the VST3 and LV2 for the current user.

On Debian and Ubuntu, first install:

```sh
sudo apt install build-essential cmake ninja-build libasound2-dev libjack-jackd2-dev libfreetype-dev libfontconfig1-dev \
    libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev libxrender-dev libgl-dev libegl-dev
```

To install by hand, copy the plug-ins to:

| | VST3 | CLAP | LV2 |
| --- | --- | --- | --- |
| Linux | `~/.vst3` | `~/.clap` | `~/.lv2` |
| macOS | `~/Library/Audio/Plug-Ins/VST3` | `~/Library/Audio/Plug-Ins/CLAP` | `~/Library/Audio/Plug-Ins/LV2` |
| Windows | `C:\Program Files\Common Files\VST3` | `C:\Program Files\Common Files\CLAP` | `%APPDATA%\LV2` |

## How it works

```
Source/dsp      The engine. Standard C++ and one FFT library, no plug-in framework.
Source/ir       Offline processing, analysis and matching of impulse responses.
Source/plugin   Parameters, state, presets, background loading (JUCE).
Source/ui       The editor (JUCE).
Tests           Engine tests, plug-in tests, benchmark.
```

- **Late reverb** (`LateReverb`): a 16-line feedback delay network. The feedback path is a paraunitary scattering matrix, two Hadamard transforms with short delays between them, so echo density grows with every pass while the loop stays lossless. Lines are read with an 8-tap windowed sinc.
- **Decay control** (`AttenuationFilter`): every line has its own 16-band filter, solved by weighted least squares with Newton steps so that the *relative* error of the decay time is minimal. Each design is checked from DC to Nyquist and is stable for any curve.
- **Early reflections** (`EarlyReflections`): image-source model of a room up to second order, for two sources and two ears.
- **Convolution** (`Convolver`): time-domain head plus three partition sizes. The large transforms are cut into small jobs spread evenly over time, on the audio thread, so the load is flat and no worker thread can miss a deadline. All kernels share one input history, which makes kernel changes seamless.
- **Real-time safety:** no allocation and no locks on the audio thread. The tests count allocations.

## Known limits

- Mono and stereo only, no surround.
- Changes to the impulse response's shape are rendered in the background and arrive a moment later. Automating them is not sample-accurate. This includes the decay time EQ when it acts on a response.
- Freeze and shimmer belong to the algorithm and do nothing when only the impulse response is heard.
- Responses that exceed 6 million samples in total are not stored in the session, only their path is.

## Licence

This source is offered under the GNU AGPL version 3, because it is built on JUCE, which is available under the AGPLv3 or a commercial licence. To distribute a closed-source version you need a JUCE licence. PFFFT and clap-juce-extensions are permissively licensed; see their repositories.

"VST" is a trademark of Steinberg Media Technologies GmbH.
