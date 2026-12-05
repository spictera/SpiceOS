jar_mod.h is the jar_mod v0.01 decoder published in raylib 4.0.0:
https://github.com/raysan5/raylib/blob/4.0.0/src/external/jar_mod.h
The original authorship and license are retained in the header.
Local changes disable stdio-based loading, make PCM samples explicitly signed
on RISC-V, bound fine-tune indexes, stop completed one-shot samples, and correct
wrapping of loops whose start is nonzero. The adapter validates MOD lengths,
orders, instruments and loop ranges before the decoder sees the data.
