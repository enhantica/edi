# 0107. Voice input with a local Whisper model

- **Status:** Accepted
- **Date:** 2026-11-27
- **Implementation:** ✅ Implemented — the microphone button is always shown (section 8), also where decision 1 would
  hide it
- **Priority:** Medium

## Context

Users asked to talk to the AI assistant instead of typing (edi #185). Typing a long question about a fit is slow, and
some users are faster at speaking than at writing English. The owner set the shape on 2026-11-27: a microphone button in
the assistant's message box, speech recognised on the user's own computer, and a model that is installed only by users
who choose it.

The assistant is desktop only (ADR-0057), so is voice input. The installer already has one optional component, the AI
assistant runtime, and shows its choices as rows on the folder page instead of a component tree (ADR-0071).

## Decision

1. **Engine.** [whisper.cpp](https://github.com/ggml-org/whisper.cpp) release `v1.9.6`, which includes ggml. CMake
   downloads the release archive once with `FetchContent` and checks its SHA-256
   (`7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445`), as `cmake/EdiGuiBase.cmake` does for
   gui-components; `EDI_WHISPER_SRC` points at an unpacked copy for offline builds. It is built as a static library, CPU
   only, with `GGML_NATIVE` off so an installer runs on other machines than the build machine. On x86-64 it uses AVX2,
   FMA and F16C, present in Intel CPUs since 2013 and AMD since 2015; on Apple silicon ggml uses NEON and the Accelerate
   framework. ggml is built without run-time dispatch, so the app checks the processor itself (CPUID and the operating
   system's AVX state) and shows no microphone button where those instructions are missing. No GPU backend: Metal or
   CUDA would add shader or driver packaging for a speed the CPU already gives (§Speed). It is built with the assistant
   (`EDI_APP_ASSISTANT`), so it is in the desktop app and not in WebAssembly.
2. **Model.** The multilingual Whisper "small" model in whisper.cpp's format, quantized to q5_1:
   `ggml-small-q5_1.bin`, 190 085 487 bytes, SHA-256
   `ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb`. The owner chose small as the middle size: tiny
   and base make too many mistakes on technical words, medium and large are 0.5 to 1.1 GB and slow on a laptop CPU.
   `tools/deps/voice/models.json` pins its URL at a fixed commit of the Hugging Face repository
   `ggerganov/whisper.cpp`, its size and its hash; `tools/deps/voice/fetch.py` downloads it over HTTPS into a cache and
   refuses a file whose size or hash differs. Packaging downloads it; the app never downloads anything, and the model
   is never committed. Tests use the tiny q5_1 model (32 152 673 bytes) pinned in the same file. Speech is told from
   other sound by whisper.cpp's voice activity detector with the Silero model in its format, `ggml-silero-v6.2.0.bin`
   (885 098 bytes, SHA-256 `2aa269b785eeb53a82983a20501ddf7c1d9c48e33ab63a41391ac6c9f7fb6987`, from the Hugging Face
   repository `ggml-org/whisper-vad` at a fixed commit), pinned and fetched the same way and used by the app and the
   tests alike (§8).
3. **Optional component.** The installer component `org.easydiffraction.app.voice`, "Voice input for AI assistants" (the name since edi-feedback 164),
   holds the model, the detector and a small manifest (`voice-model.json`: file name, size and SHA-256 of each, the
   detector's under `vad`) under `share/edi/voice/`; on
   macOS this is beside the signed application bundle, like the assistant runtime. It is unticked by default and
   depends on EasyDiffraction. Its row on the folder page is the last, below the AI assistant rows and built as they
   are (ADR-0071), with its size; its sorting priority is 70, below every assistant's. Its input identity (ADR-0111),
   which decides whether a release carries a new copy of it, is its metadata, the model's pinned SHA-256, the
   whisper.cpp version and a build number, and no whole file (its `COMPONENT_INPUTS` entry in
   `tools/installer/package.py`): the pin file also holds the test model and the engine's CMake file its build options.
   Both installers carry the component, and Maintenance Tool's Change components page adds and removes it: the stable
   online repository holds it like the assistants, its archive a GitHub release asset (ADR-0071), so the download site
   never holds the 190 MB, and its input identity means the archive is uploaded and
   downloaded only when one of them changes (ADR-0111). Before that only the offline installer carried it. A testing
   online repository still withholds it, since the testing channel has no route for its archive yet (ADR-0071). The engine
   itself is part of the app on every desktop system, a few megabytes; without the component the app has no model, and
   the microphone button then opens the note the assistant's button opens without its component (§8). At start the app checks that the manifest exists and that the model file
   has the stated size; packaging checks the staged model against the pin in `tools/deps/voice/models.json` and writes
   the manifest from that pin, and the installer's payload manifest checks it again. A change takes effect after a
   restart, as for the assistant.
4. **Audio and privacy.** Qt Multimedia's `QAudioSource` records from the default input in the device's own format,
   and the app converts it to 16 kHz mono in memory with a windowed-sinc resampler, so nothing above 8 kHz folds back
   into speech. Qt is never asked to change the rate: Qt 6.11's macOS rate conversion feeds the same device buffer in
   more than once and repeats pieces of the audio (QTBUG-151918, fixed in Qt 6.12). The
   samples stay in memory: they are never written to a file and never sent anywhere, and they are released when the
   text is ready or the recording is cancelled. A recording stops when the user presses the button again, after two
   seconds of silence following speech, or after two minutes. A press keeps the end of the recording: the audio the
   device buffered since its last read and the samples the resampler holds back are taken before recognition starts; a
   cancel drops them. Only Qt Multimedia's audio input is used; its FFmpeg media plugin is not shipped. The run log
   (category `edi.voice`) records each step, why a recording stopped or was cancelled and how long recognition took,
   never audio or text.
5. **Permission.** On first use the app asks for Qt's `QMicrophonePermission`. The macOS bundle's Info.plist
   (`app/resources/macos/Info.plist.in`, given to CMake so Qt links its microphone permission plugin) declares
   `NSMicrophoneUsageDescription` ("EasyDiffraction uses the microphone only when you press the microphone button in
   the assistant, to turn your speech into text on this computer.") and the signed app has the
   `com.apple.security.device.audio-input` entitlement. Windows reports a blocked microphone through its privacy
   settings as a failed recording. Refused permission and a missing microphone each get one plain message in the
   message box's place, naming what the user can do.
6. **Recognition.** The recording is recognised in one pass after it stops, off the GUI thread on a thread pool of its
   own with one thread (ADR-0020's worker is for calculations), so recordings are recognised one at a time. A cancel
   before a job starts means its model is never opened, and the audio goes at once; a cancel during recognition stops
   whisper through its abort callback. A failure in the job, such as too little memory for the model, becomes the
   message. Whisper uses one thread fewer than the processor has cores, at most eight (§Speed): its threads wait for
   each other by spinning, so one losing its core to the app's own drawing would hold up every step (with every core,
   the app on a CI machine was still recognising the test clip after ten seconds, against 1.8 s without a window). The
   model path is handed to whisper as UTF-8, which it turns into a wide path on Windows, so an install folder outside
   the code page works. The text is inserted at the cursor in the
   message box and is never sent by itself; the user edits it and sends it as typed text. A recording belongs to the
   message box that started it: hiding the assistant, switching or clearing the conversation, or a disconnect cancels
   it, and a late result for another owner is dropped.
7. **Language.** English is the default for new settings: with detection on, the multilingual model wrote English
   speech in Cyrillic (the owner, 2026-11-27). The assistant preferences offer Detect first, then every language
   whisper.cpp lists, so the list cannot disagree with the model; it is the searchable combo box every long list uses
   (ADR-0017 §7). A saved choice keeps its value, and the bundled model stays multilingual.
8. **Composer button.** A round microphone button, the same component and size as the stop and send buttons, sits to
   their left. One press starts listening, the next stops and recognises. There is no cancel button; Escape anywhere
   in the message box cancels. While listening the button takes the accent colour and a row of 16 accent-coloured
   dots beside it ripples gently from right to left, so it never looks frozen in silence; the voice raises the dots
   into bars that move the same way. While recognising the button's microphone is dimmed, with no spinner, and the dots
   keep a slower, smaller ripple until the text is in; Escape stops it and another press does not, so a press just after
   the silence stop keeps the recording. No words say the state (the owner, 2026-11-28); the button's accessible
   description does. With animations off the dots stay still and light from the left with the level. A recording in
   which no speech was heard is not recognised, since Whisper makes up text from silence; the box says "Nothing was
   heard." The detector (§2) decides what is speech, not a loudness rule: no rule on 30 ms levels can tell an even
   phrase that starts with the recording and ends where a microphone's noise gate closes from a room whose capture
   falls to digital silence, as the two look the same in levels. It reads the recording in frames of 512 samples
   (32 ms) as it arrives and keeps its state from frame to frame; each recording starts it afresh, since the engine
   leaves its state uncleared and gave different results for the same audio without that. With Silero's own defaults
   a frame is speech at a probability of 0.5, a recording holds speech after 250 ms of such frames, and speech goes on
   while frames stay above 0.35, so the two-second silence stop counts from the last of those and a press decides on
   the same frames. The detector misses speech for a few seconds after the voice falls 25 dB or more at once, so it
   hears the recording through a gain: the loudest recent frame, followed at once when louder and falling 20 dB a
   second, is brought to -20 dBFS, by raising only and by 40 dB at most. Whisper gets the recording as captured.
   Measured on 2026-11-28 with whisper.cpp `v1.9.6` streaming 100 ms pieces as the microphone does, on the fixture
   recording `tests/fixtures/assistant_voice/inaugural.wav` and the recorded classroom `classroom-noise.wav`
   (ventilation and a ceiling light):

   | Recording | Frames at 0.5 or more | Longest gap in the speech |
   |---|---|---|
   | Speech at -20, -45, -55 and -60 dBFS | 234, 244, 240, 237 | 0.70 to 1.02 s |
   | 1.5 s of speech from the first sample behind a gate, 4:1 | 26 to 27 | 0.06 s |
   | All of it from the first sample behind a gate, 4:1 | 178 | 1.12 s |
   | Speech in the recorded room 10 dB and 5 dB below it | 236, 219 | 0.58 s |
   | Speech that falls 20, 25, 30 and 40 dB after 2 s | 237, 237, 236, 222 | 1.15 to 1.18 s |
   | The room at -22, -40 and -55 dBFS; after or between digital silence | none (highest 0.16) | |
   | Digital silence, white noise, a click, keys typed behind a gate | none (highest 0.07) | |

   Without the gain the falls of 25 and 30 dB left gaps of 3.4 and 3.7 s, so the silence stop came during the quiet
   part. One case is still outside what it does: speech pushed through a gate 10 dB below its loudest and compressed
   8:1 was heard only up to 9.0 s of its 11.3 s, so the silence stop would cut its last words. The level meter still
   shows the loudness of each frame. The button is always shown (the owner,
   2026-11-27). Without the component, or on a processor without AVX2, a press opens the same note as the assistant's
   button without the assistant (ADR-0071): what is missing and the route this installation has, decided in one place
   (`voice_install_route`): on a managed stable installation, Maintenance Tool's Add or remove components, with the link
   to Updates in Preferences; on a testing installation, whose repository withholds the component (§3), or an
   unmanaged copy, the offline installer, with the link to the desktop download page.

## Speed

Measured on 2026-11-27 with whisper.cpp `v1.9.6` built as above (AVX2, no OpenMP) and its `whisper-cli`, on a shared
Intel Xeon (Cascade Lake) virtual machine, for a 15-second clip of the public-domain JFK sample that ships with
whisper.cpp, repeated to 15 s:

| Model | Threads | Language | Encoder | Total |
|---|---|---|---|---|
| small q5_1 | 4 | detected | 11.7 s (two passes) | 13.2 to 13.5 s (three runs) |
| small q5_1 | 8 | detected | 6.4 s (two passes) | 8.9 s |
| small q5_1 | 4 | English | 5.0 s | 7.6 s |
| small q5_1 | 8 | English | 2.8 s | 5.0 s |
| tiny q5_1 | 4 | detected | | 2.0 to 2.1 s (three runs) |
| small q5_1 on Apple silicon (below) | 2 | detected | | 9.7 s for 14 s of audio |

Loading the small model takes 0.2 to 0.3 s and 470 MB of memory, so the app loads it for each recording and frees it
after. Detecting the language costs a second encoder pass; a fixed language in the preferences takes it away. A
shorter encoder window (`audio_ctx`) halved the encoder time but made the model repeat the phrase, so it is not used.
On a GitHub-hosted Apple silicon runner (macos-15-arm64, 3 cores, so 2 threads; run 46043396853, 2026-11-27) the
app's own route recognised the 14 s recording of `tests/fixtures/assistant_voice/inaugural.wav` in 9.7 s with language
detection, loading the model included; a laptop with more cores uses more threads. CI never asserts a time.

## Licences

whisper.cpp and ggml are MIT. OpenAI released the Whisper code and model weights under MIT; the converted and quantized
files keep that licence. Qt Multimedia is LGPL-3.0 like the rest of Qt the desktop app links (ADR-0008); the app
ships its audio input only, not its FFmpeg media plugin. The Silero voice activity detector and its model are MIT
(the Silero Team), converted for whisper.cpp. All four are rows in `DEPENDENCIES.md` with their texts in
`THIRD-PARTY-NOTICES`. The test recording `classroom-noise.wav` is CC BY 4.0, credited in its fixture folder.

## Consequences

- Users who want voice input download 190 MB more, when they tick it in either installer or add it with Maintenance
  Tool; the offline installer, which carries every component, grows by the model's 190 MB; everyone else gets the same
  online installer, apart from the engine's few megabytes in the app.
- The desktop build needs Qt Multimedia and downloads the whisper.cpp archive once per build directory.
- The installer and Maintenance Tool have one more row, on the assistant's page, and installer qualification runs with
  and without voice input. Qt Multimedia's media plugins are never deployed: Linux and Windows skip the plugin type, and
  on macOS `tools/installer/build.py` removes them and the libraries only they load; the bundle audit refuses FFmpeg.
- A development build on macOS is not an application bundle, so macOS refuses it the microphone and the message box
  says so; the installed bundle carries the usage text and the permission plugin.
- Tests never use a real microphone. Inside a pytest run the app takes a recorded clip, a model path and a simulated
  missing device or refused permission from `EDI_TEST_ASSISTANT_VOICE_*` variables
  (`tests/fixtures/assistant_voice/README.md`); pull request CI runs that journey and the recogniser test on the tiny
  model and the detector, staged together, and the installed app's smoke receipt recognises a second of silence with
  the shipped model.
- x86-64 CPUs older than AVX2 cannot use voice input and see no microphone button; the rest of the app is unaffected
  because whisper code runs only after that check.
- Recognition starts after the user stops speaking. Showing words while the user speaks is left for later.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Operating system dictation (macOS Speech, Windows speech recognition, nothing on Linux) | No Linux, a different quality and language set per system, and Windows' good recogniser is online. |
| A cloud speech service or the assistant provider's audio input | Sends the user's voice off the computer; the owner asked for local recognition. |
| Whisper tiny, base or medium, or large-v3-turbo | Tiny and base mistake technical words; medium (539 MB at q5_0) and large-v3-turbo (574 MB at q5_0) cost three times the download for a smaller gain than small gives over base. |
| Download the model when the user first presses the button | The app would need network access and a download it can verify at run time; an installer component keeps the app offline and lets Maintenance Tool remove the model. |
| Vosk or another engine | One model per language and text without punctuation; Whisper detects the language and writes sentences. |
| A conda package for the model, like `edi-assistant-runtime` | Puts 190 MB into every developer's `app` environment; a pinned file fetched only by packaging and tests is enough. |
| miniaudio for capture | One more vendored dependency; Qt already gives capture and the permission API. |
| Streaming partial text while speaking | More code and a busier message box; left for a later task. |
