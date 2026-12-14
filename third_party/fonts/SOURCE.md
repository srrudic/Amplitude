# Font sources

`5x7.bdf`, `6x10.bdf` and `7x13.bdf` are three of the "misc-fixed" Unicode
bitmap fonts maintained by Markus Kuhn, taken from
https://www.cl.cam.ac.uk/~mgk25/download/ucs-fonts.tar.gz. They are in the
public domain; `README` is the file that accompanies them.

`DejaVuSansMono.ttf` is from DejaVu fonts 2.37,
https://dejavu-fonts.github.io/. Its licence is in `LICENSE.DejaVu`.

`make fonts` converts the bitmap fonts into `src/font_data.c` with
`tools/genfont.py`, and cuts DejaVu Sans Mono down to the same characters in
`src/outline_data.c` with `tools/genoutline.py`.
