# Keymap translation

`keymap.c` translates Linux/virtio physical EV_KEY events into Unicode characters
and logical navigation keys. It is a reusable C module with no LVGL, hardware or
kernel dependencies. It is currently linked into Workbench, rather than exported
as a resident keymap.library ABI. Raw device events remain unchanged.

Supported layouts: US, Swedish/Finnish, Norwegian, Danish, UK, German/Austrian,
French (AZERTY), Spanish, Italian, Portuguese and Polish (Programmers). Each keyboard has independent
Shift/Control/Alt, Caps Lock, Num Lock and dead-accent state. Swedish input supports
å/ä/ö and their uppercase forms, AltGr symbols (`@`, braces, brackets, backslash,
pipe, euro), the ISO extra key, keypad comma, and common Latin accent composition.
Dead accent + Space emits the accent; unmatched combinations emit both characters.
This is the common Swedish layout, not a complete XKB/IME implementation.

Workbench adapts the Unicode results to LVGL's packed UTF-8 keypad API and retains
the translated key until its physical release. The supplemental DejaVu Sans font
provides Latin-1, Latin Extended-A and euro glyphs; licensing and source font are in `assets/fonts/`.

Select **Preferences → Keyboard → Swedish (SE)**. The choice applies to all
Workbench controls immediately and is saved as:

```
/ENVARC/sys/keymap-<authenticated-user-ID>.prefs
```

For example, the default user's file is `keymap-1001.prefs` and contains:

```
layout=se
```

`layout=us` selects US. Other layout codes are `no`, `dk`, `uk`, `de`, `fr`,
`es`, `it`, `pt` and `pl`. Polish Shift/AltGr and Caps Lock produce the
corresponding uppercase/lowercase accented letters. A missing or invalid file defaults to US. Workbench obtains
the user ID through the existing authenticated message-credential API; it does
not infer identity from a task name. If storage is full or not writable, the UI
reports that the selection applies only for the session. Keyboard settings are
persistent; the existing appearance settings remain session-only.

Validation:

```sh
make test-keymap-host
make test-keymap
```

Host sanitizer tests cover Unicode mappings, modifiers, AltGr, caps/repeat,
accents and independent keyboard state. The QEMU test selects Swedish through
Preferences, types Swedish characters, saves the per-user file, restarts on the
same disposable disk, and verifies Swedish punctuation through the browser's
address field. It does not modify the user's disk.

The supplied `keymap.c.new` and `keymap.h.new` remain unchanged for reference.
Their mappings are integrated into the live files. The live header retains the
existing special-key range above Unicode (`0x110001`) and declares the layout
and state types before function prototypes. Regenerate the bundled fallback font
with `python3 tools/generate_keymap_font.py` (Pillow required).
