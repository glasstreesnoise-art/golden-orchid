# Golden Orchid — Investigación Funcional y Arquitectura Técnica

> Estado de referencia inicial: commit `b7fe9ce` (VST3 mínimo Windows x64, SDK Steinberg 3.8.1, CI MSVC 2022, 537 tests validator aprobados).
> Este documento mantiene el diseño musical, el flujo de señales y la matriz real de estado (`IMPLEMENTADO` / `PARCIAL` / `PENDIENTE`).

## 1. Investigación Funcional de Referencia

### 1.1 Golden Orchid (Love Hultén, 2026)
- Referencia: `https://www.youtube.com/watch?v=t2nEeC1XJj4`
- Reinterpretación artesanal del sintetizador armónico **Orchid ORC-1** combinado con un **eco de cinta personalizado** (inspirado en máquinas clásicas tipo Space Echo / cinta analógica cálida).
- Identidad visual y sonora: estética cálida de madera/nogal oscuro, aluminio/latón dorado champán, teclas marfil, pantalla OLED retro ámbar/verde agua y carretes de cinta analógica en movimiento.
- Foco creativo: inmediatez armónica + carácter vintage de cinta degradada, saturada y modulada.

### 1.2 Orchid ORC-1 (Telepathic Instruments)
Funciones analizadas y mejoradas para **Golden Orchid**:

- **Matriz de acordes (2×4):**
  - Fila superior (calidad): `DIM`, `MIN`, `MAJ`, `SUS`.
  - Fila inferior (extensiones combinables): `6`, `m7`, `M7`, `9`.
  - Combinaciones extendidas y jazz (`m7b5`, `dim7`, `maj9`, `add9`, `13`, `7sus4`, `6/9`, `aug`, `5`).
- **Voicing Dial:** giro continuo por inversiones y aperturas de octava/drop voicings en tiempo real. *Mejora Golden Orchid:* parámetro `Voice Spread` (cerrado / 1 oct / abierto / amplio 2 oct) para evitar la "cárcel de 1 octava" del ORC-1.
- **Key Mode:** bloqueo diatónico por tonalidad y escala. *Mejora Golden Orchid:* 10 escalas (`Chromatic/Off`, `Major`, `Natural Minor`, `Dorian`, `Phrygian`, `Lydian`, `Mixolydian`, `Harmonic Minor`, `Melodic Minor`, `Pentatonic Minor`).
- **Play Tiers:** `Simple`, `Advanced`, `Free` + modo `Direct` (para que un teclado MIDI externo pueda tocar acordes propios sin pasar por el generador — resolviendo otra limitación clave del ORC-1).
- **Modos de interpretación:** `Off`, `Strum` (1 y 2 oct), `Slop` (humanización aleatoria real por pulsación), `Arpeggiator` (sincronizado al tempo, Up / Down / UpDown / Random, opción de escalado por densidad del acorde), `Pattern` (12 patrones rítmicos), `Harp` (cascada multi-octava). *Mejora Golden Orchid:* función **Latch / Hold** real.
- **Bajo independiente:** voz monofónica dedicada con modos `Off`, `Follow`, `Fifth`, `Walk`, `Solo`, transposición de octava, glide, patrones rítmicos propios y 12 timbres dedicados.
- **Motores sonoros (16 voces polifónicas):**
  1. **Virtual Analog (VA):** doble oscilador PolyBLEP (Saw/Pulse/Tri) + sub + drift analógico + filtro ZDF SVF 24dB/oct + envolventes.
  2. **FM (4 operadores):** algoritmos clásicos (EP tine, pad/brass, campana/vidrio, metálico/complejo) con índices sensibles a la velocidad.
  3. **Reed Piano:** síntesis híbrida inspirada en piano eléctrico de lengüetas (armónicos de reed + ataque de martillo + bark/overdrive + trémolo estéreo).
  4. **Tape Keys (identidad propia):** pad/órgano/cuerdas lo-fi con formantes cálidos, wow/flutter sutil y saturación de cinta.
- **Looper MIDI de acordes y bajo:** grabación de eventos musicales (no audio congelado), lo que permite cambiar de motor, voicing y eco en vivo sobre el loop. Soporta `Rec` (armado o inmediato), `Play`, `Overdub`, `Undo` multinivel (hasta 8 niveles), `Clear`, longitudes 1/2/4/8 compases y cuantización opcional.
- **Batería integrada:** 6 voces sintetizadas (`Kick`, `Snare`, `CH`, `OH`, `Clap/Rim`, `Shaker`) + 20 patrones musicales sincronizados al tempo con variaciones (`A`, `B`, `Fill`), swing, saturación de bus y reverb de sala.
- **Eco de cinta personalizado:** 3 cabezales estéreo, 11 combinaciones clásicas + modo libre/sync, saturación magnética asimétrica, degradación progresiva en el loop de realimentación (LP/HP/ruido sutil), wow y flutter con interpolación cúbica de Hermite, 4 comportamientos (`Studio`, `Warm RE`, `Aged Tape`, `Dub Drift`) y limitador de seguridad para auto-oscilación musical.
- **Reverb estéreo complementaria:** reverb tipo plate/spring modulada para profundidad inmediata.

## 2. Flujo de Señales

```text
Host MIDI / GUI Keybed / Chord Matrix
            │
            ▼
  [Harmony Engine] ──► (Key Mode, Chord Quality/Ext, Tier, Voicing Dial, Spread)
            │
            ├──────────────────────────────┐
            ▼                              ▼
  [Chord Looper (MIDI Events)]     [Live Chord Snapshot]
            │                              │
            └──────────┬───────────────────┘
                       ▼
        [Performance Engine] (Off, Strum, Slop, Arp, Pattern, Harp, Latch)
                       │
          ┌────────────┴────────────┐
          ▼                         ▼
  [Synth Voice Pool (16v)]   [Bass Engine + Bass Synth (mono + glide)]
  (VA / FM / Reed / Tape)    (Off / Follow / Fifth / Walk / Solo)
          │                         │
          ▼                         │
  [Chorus / Warm Drive]             │
          │                         │
          └────────────┬────────────┘
                       ▼
              [Harmonic Bus Mix] ◄──────── [Drum Sequencer + Drum Synth (6v)]
                       │                   (Bus Sat + Room Reverb)
                       ▼
             [Golden Tape Echo]
       (3 Heads, Sat, Degrade, Wow/Flutter)
                       │
                       ▼
             [Plate/Spring Reverb]
                       │
                       ▼
          [Master Gain + Soft Limiter]
                       │
                       ▼
                Stereo Out (32-bit float)
```

## 3. Reglas de Tiempo Real y Licencias

- **Cero asignaciones dinámicas** (`malloc`/`new`/`std::vector::push_back`) dentro de `Processor::process` ni en `InstrumentEngine::process`.
- **Cero dependencias GPL / JUCE / VSTGUI.** Solo SDK oficial Steinberg VST3 (MIT) + Direct2D/DirectWrite nativo de Windows SDK para la GUI.
- **Class IDs inmutables** para compatibilidad total con proyectos de Cubase 12 y Cubase 15:
  - Processor UID: `{CBD33EE8-37F1-49D4-9917-619B31B803EA}`
  - Controller UID: `{22DCB757-586C-4A46-835C-C97B80DDEF92}`
- **Runtime CRT estático (`/MT`)** en Windows x64.

## 4. Compatibilidad de Estado (`setState` / `getState`)

- Versión 1 (heredada de `b7fe9ce`): `int32 version=1` + `double gain`. Se mantiene lectura compatible hacia atrás.
- Versión 2 (Golden Orchid completo): `int32 version=2` + bloque de parámetros normalizados + bloque opcional de loop MIDI guardado (eventos de acorde/bajo + longitud + estado).

## 5. Matriz de Estado de Implementación

Se actualizará conforme cada módulo quede implementado y verificado:

| Módulo | Estado | Notas |
|---|---|---|
| Esqueleto VST3 / CI Windows | IMPLEMENTADO | Base `b7fe9ce` preservada, FUIDs intactos |
| Harmony Engine (acordes, escalas, voicing, spread) | IMPLEMENTADO | 10 escalas, 7 calidades, 4 ext., 4 spreads, Voicing Dial, naming (probado en unit tests) |
| Performance Engine (Strum, Slop, Arp, Pattern, Harp, Latch) | IMPLEMENTADO | 6 modos + Latch + density-sync + 12 patrones (probado en unit tests) |
| Motores sonoros (VA, FM, Reed Piano, Tape Keys) | IMPLEMENTADO | 16 voces polifónicas + chorus/trémolo (probado en unit tests) |
| Bass Engine + Bass Synth (12 presets) | IMPLEMENTADO | Off/Follow/Fifth/Walk/Solo, 8 patrones, glide, 12 timbres (probado en unit tests) |
| Looper MIDI (Rec, Play, Overdub, Undo, Quantize) | IMPLEMENTADO | Zero-alloc, 8 niveles undo, cuantización 1/8 y 1/16, serialización estado v2 (probado) |
| Drum Sequencer + Synth (6 voces, 20 patrones) | IMPLEMENTADO | Variaciones A/B/Fill, swing, sat, room, send a Tape Echo (probado) |
| Golden Tape Echo + Plate Reverb | IMPLEMENTADO | 3 cabezales, 11 combos, sat, wear, wow/flutter, 4 modos, limitador seguro (probado) |
| Presets y persistencia estado v2 | IMPLEMENTADO | 24 presets de fábrica + estado v2 compatible hacia atrás con v1 |
| GUI nativa Direct2D/DirectWrite | IMPLEMENTADO | Render software `ID2D1DCRenderTarget` + backbuffer DIB 32-bit + `BitBlt`/`StretchBlt` (`SetBrushOrgEx` tras `HALFTONE`), `HMODULE` propio de DLL con `UnregisterClassW` seguro al descargar, `HWND` explícito en `wndProc`/`handleMessage` (corrige `NULL` durante `WM_NCCREATE`/`WM_CREATE`/`WM_NCDESTROY`), gestos únicos `begin/perform/endEdit` al arrastrar perillas, sanitización de telemetría en `paint()`, `onSize`, `WM_PRINTCLIENT`, detach seguro desde `Controller` (pendiente prueba visual en DAWs) |
| Suite de pruebas unitarias DSP/Harmony | IMPLEMENTADO | 13.587 aserciones aprobadas en Linux (`-Wall -Wextra -Wpedantic -Werror -pthread -fsanitize=address,undefined`), incluyendo anti-acople idle, matriz SR 22k–384kHz / bloques 1–4096, fuzz NaN/Inf (engine y DSP directo), notas liberadas fuera de orden, cambio `PlayTier`/`BassMode` en caliente, `ChordLooper` shrink-wrap/restore, concurrencia y ciclo de vida; integrada en CTest/CI |
| Integración VST3 (MIDI, Tempo, Looper, Estado, 64-bit) | IMPLEMENTADO | Sin mensajería en hilo de audio (`PollTelemetry` en hilo UI + guardia `isInitialized_` + seqlock), cola SPSC lock-free `GuiNote`, handoff thread-safe `setState`/`getState` con `appliedStateSeq_` atómico y orden seguro de restauración del looper (eventos antes de `kLoopStateId`, coerción de `Rec`/`Overdub`), `setProcessing`, limpieza de canales extra, guardia NaN en `silenceFlags`, soporte `kSample32` + `kSample64` (double convertido desde float 32-bit interno) + salida mono/estéreo, MIDI sample-accurate, `Host Sync`. Nota: `kChordPresetId` (ID 41) permanece reservado sin conectar aún al motor/GUI |
| Validación CI GitHub Actions (MSVC + CTest + validator) | IMPLEMENTADO | Build Windows x64 MSVC 2022 + `ctest` (`golden_orchid_tests`) + Steinberg `validator.exe -e` (32-bit y 64-bit) |
