# Font source

`DejaVuSansMono-Bold.ttf` is from DejaVu fonts 2.37,
https://dejavu-fonts.github.io/. Its licence is in `LICENSE.DejaVu`.

`make fonts` cuts it down to the characters the player shows, in
`src/outline_data.c`, with `tools/genoutline.py`.
