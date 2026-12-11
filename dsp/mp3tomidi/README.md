# dsp/mp3tomidi

Zero-weight pure-DSP audio-to-MIDI transcriber (`.mp3`, `.wav`, `.flac`,
`.ogg` -> `.mid`).

Uses `third_party/miniaudio` for decoding (plus a fast built-in
RIFF/WAVE reader for 8/16/24/32-bit PCM and 32/64-bit IEEE float),
multi-resolution HPSS + iterative multi-pitch Viterbi HMM transcription,
two-pass self-bootstrapped drum detection, adaptive drum-template
subtraction, duple-subdivision autocorrelation tempo estimation, and
audio-driven `CC7`/`CC11`/`CC74` expression extraction.
