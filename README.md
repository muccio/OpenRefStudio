# OpenRef Studio

**Cross-Platform Audio Calibration, Translation & Acoustic Room Measurement Plugin**

Built with **C++20**, **JUCE 8**, and **CMake** for **macOS Universal (`arm64` + `x86_64`: VST3, AU, Standalone)** and **Windows (`x64`: VST3, Standalone)**.

[![Build OpenRef Studio (macOS & Windows)](https://github.com/muccio/OpenRefStudio/actions/workflows/build.yml/badge.svg)](https://github.com/muccio/OpenRefStudio/actions/workflows/build.yml)

---

## Features

- **Real-Time Safe Dual-Stage DSP (`OpenRefDSP`)**:
  - Zero heap allocations, zero locks, and zero I/O in `processBlock()`.
  - Quad-buffered atomic slot handoff from a background rebuild thread with a **15 ms equal-power crossfade**.
  - **3 Phase Modes**:
    1. **Zero Latency (IIR)**: double-precision RBJ biquad cascade (`PK`, `LSC`, `HSC`, `LP`, `HP`) with proportional Dry/Wet dB scaling.
    2. **Minimum Phase (FIR)**: Real Cepstrum + causal lifter FIR synthesis at host sample rate via `juce::dsp::Convolution`.
    3. **Linear Phase (FIR)**: symmetric Kaiser-windowed FIR (`2048` / `4096` / `8192` taps) with exact DAW latency compensation (`taps / 2`).
  - **BS2B Crossfeed**: complementary 1st-order frequency-dependent stereo crossfeed with flat mono center sum.
  - **Safe Headroom & Safety Limiter**: automatic peak positive gain attenuation across 20 Hz – 20 kHz + brickwall `-0.3 dBFS` stereo-linked safety limiter.
  - **Monitor Section**: delay-matched `Bypass`, `Mono`, `Mid`, `Side`, `Swap L/R`, `Dim (-15 dB)`, `Output Trim`, and `A/B/C/D` snapshot slots.

- **Translation & Profile-on-Profile Emulation**:
  - 7 built-in studio/consumer target curves (*Yamaha NS-10M*, *Auratone 5C Cube*, *Car Stereo*, *Smartphone*, *Laptop*, *Club PA*, *Living Room TV*).
  - Load any second AutoEq/Spinorama/local profile inverted (`makeInvertedDeviceProfile`) to audition mixes through another device's raw coloration.

- **Integrated Room Measurement (`RoomMeasurer` + `MicProfiles`)**:
  - **Farina Log Sine Sweep** (`20 Hz – 20 kHz`, `2–5 s`) with strict **Feedback Guard** (live mic pass-through muted during monitoring/sweeps), clip/SNR check, and asymmetric window (`-5 ms` pre / `+200 ms` post) rejecting harmonic distortion artifacts.
  - Multi-position RMS power averaging (1–5 takes), `1/6-oct` & psychoacoustic smoothing, `Flat` or `Room Tilt (-0.8 dB/oct)` targets, and strict `[-12 dB, +6 dB]` boost clamp over configurable `[fMin, fMax]`.
  - Built-in mic compensation LUTs (*Shure SM58*, *Laptop MEMS*, *Generic*) plus `.cal/.txt` parser, and greedy + coordinate-descent **10-band Auto-PEQ** fitter.

- **Parsers, Online Repo Browser & Offline State**:
  - Parses AutoEq `.csv`, EqualizerAPO/REW `.txt`, `GraphicEQ:` `.txt`, `.wav` IRs, and `.cal` files (file chooser + Drag & Drop).
  - Async `RepoManager` with local OS cache (`userApplicationDataDirectory/OpenRefStudio`) for AutoEq headphones, Spinorama speakers, and local profiles.
  - Embeds full calibration and translation curves/IRs in plugin XML state for identical offline DAW recall.

---

## Building & Testing

```bash
# Configure (macOS Universal arm64 + x86_64)
cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release

# Build unit tests and plugin targets (VST3, AU, Standalone)
cmake --build build --target OpenRefTests OpenRefPlugin_All --parallel

# Run Catch2 test suite
ctest --test-dir build --output-on-failure
```

---

## Project Layout

```text
OpenRefStudio/
├── CMakeLists.txt
├── .github/workflows/build.yml
├── Source/
│   ├── PluginProcessor.{h,cpp}
│   ├── PluginEditor.{h,cpp}
│   ├── DSP/
│   │   ├── BiquadCascade.{h,cpp}
│   │   ├── FirSynthesizer.{h,cpp}
│   │   ├── CrossfeedBS2B.{h,cpp}
│   │   ├── DualStageEngine.{h,cpp}
│   │   ├── RoomMeasurer.{h,cpp}
│   │   └── MicProfiles.h
│   ├── Profiles/
│   │   ├── ProfileModels.h
│   │   ├── ProfileParser.{h,cpp}
│   │   └── TranslationPresets.h
│   ├── Network/
│   │   └── RepoManager.{h,cpp}
│   └── UI/
│       ├── ResponseGraph.{h,cpp}
│       ├── ProfileBrowser.{h,cpp}
│       └── MeasurementWizard.{h,cpp}
└── Tests/
    └── DSPTests.cpp
```

---

## 🍎 Installazione su macOS (Risoluzione blocco Gatekeeper / "File danneggiato")

Poiché le build open-source non sono firmate con un certificato Apple Developer a pagamento, macOS applica l'attributo di quarantena ai file scaricati dal browser, mostrando l'avviso *"è danneggiato e non può essere aperto"* o *"Impossibile aprire l'applicazione"* (senza il pulsante "Apri comunque" nelle Impostazioni di Sistema).

### 1. Rimuovere la quarantena prima dell'avvio
Puoi eseguire con doppio clic lo script **`Fix_macOS_Permissions.command`** incluso nell'archivio `.zip`, oppure aprire il **Terminale** e lanciare il comando corrispondente al file scaricato:

**Per i Plugin VST3 / AU:**
```bash
# Dopo aver copiato i plugin nelle cartelle di sistema (o utente):
sudo xattr -cr "/Library/Audio/Plug-Ins/VST3/OpenRef Studio.vst3"
sudo codesign --force --deep --sign - "/Library/Audio/Plug-Ins/VST3/OpenRef Studio.vst3"

sudo xattr -cr "/Library/Audio/Plug-Ins/Components/OpenRef Studio.component"
sudo codesign --force --deep --sign - "/Library/Audio/Plug-Ins/Components/OpenRef Studio.component"
```

**Per l'Applicazione Standalone:**
```bash
xattr -cr "/Applications/OpenRef Studio.app"
chmod +x "/Applications/OpenRef Studio.app/Contents/MacOS/"*
codesign --force --deep --sign - "/Applications/OpenRef Studio.app"
```
*(Suggerimento: puoi scrivere `xattr -cr ` nel Terminale, lasciare uno spazio e trascinare direttamente il file `.app`, `.vst3` o `.component` dentro la finestra del Terminale, poi premere Invio).*

### 2. Riattivare il plugin in Cubase (se già bloccato)
Se hai già avviato Cubase prima di eseguire il comando sopra, il plugin sarà stato inserito nella blacklist:
1. Apri Cubase e vai su **Studio > Gestione plug-in VST** (oppure clicca su *Apri il programma di gestione dei plug-in* nella finestra di avviso).
2. Seleziona la scheda **Elenco dei plug-in bloccati** (Blocklist).
3. Seleziona `OpenRef Studio.vst3`, clicca su **Riattiva** e confermalo.
