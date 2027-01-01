Measured 2027-01-01 on Intel(R) Xeon(R) Processor @ 2.60GHz (16 hardware threads), Linux-6.18.44-fc-v5701-x86_64-with-glibc2.39, Xvfb 1320×840. Medians of 3 runs (one for documents over 20 MB), lower is better. An editor was stopped when one step took longer than 300 s. "Not measured": the editor was still checking the document 600 s after its start.

### 1 MB (4,968 lines, 687 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 121 ms | 4.4 s | 2.2 s | 431 ms |
| Start until the document is loaded and the program idle | 179 ms | 9.1 s | 24.2 s | 936 ms |
| Typing on page 1: key to screen, median (95%) | 5 ms (5 ms) | 3 ms (15 ms) | 6 ms (131 ms) | 6 ms (56 ms) |
| Jump to the end | 15 ms | 22 ms | 25 ms | 198 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (5 ms) | 3 ms (14 ms) | 6 ms (26 ms) | 6 ms (33 ms) |
| Find a phrase near the end | 15 ms | 376 ms | 25 ms | 149 ms |
| Replace all | 394 ms | 851 ms | 7.1 s | 179 ms |
| Save | 277 ms | 361 ms | 107 ms | 189 ms |
| Memory after loading | 36 MB (editor 32 + TissDB 4) | 266 MB | 248 MB | 108 MB |
| Memory after replace all | 35 MB (editor 30 + TissDB 6) | 273 MB | 258 MB | 108 MB |

### 10 MB (49,606 lines, 6,694 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 120 ms | 4.8 s | 2.3 s | 535 ms |
| Start until the document is loaded and the program idle | 643 ms | 54.1 s | 13.1 s | 1.0 s |
| Typing on page 1: key to screen, median (95%) | 5 ms (6 ms) | 8 ms (27 ms) | 7 ms (28 ms) | 7 ms (62 ms) |
| Jump to the end | 15 ms | 23 ms | 25 ms | 581 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (5 ms) | 4 ms (22 ms) | 6 ms (24 ms) | 7 ms (33 ms) |
| Find a phrase near the end | 15 ms | 548 ms | 15 ms | 148 ms |
| Replace all | 2.1 s | 11.2 s | 4.5 s | 616 ms |
| Save | 847 ms | 497 ms | 450 ms | 211 ms |
| Memory after loading | 48 MB (editor 33 + TissDB 16) | 406 MB | 263 MB | 116 MB |
| Memory after replace all | 51 MB (editor 30 + TissDB 21) | 430 MB | 298 MB | 118 MB |

### 50 MB (247,916 lines, 33,854 matches replaced)

| | Haba context editor | LibreOffice Writer 26.2.5.2 | GNOME Text Editor 46.3 | GNU Emacs 30.2 |
|---|---:|---:|---:|---:|
| Start until the first text is on screen | 130 ms | 6.4 s | 2.2 s | 796 ms |
| Start until the document is loaded and the program idle | 2.7 s | > 600 s | 55.5 s | 1.3 s |
| Typing on page 1: key to screen, median (95%) | 4 ms (5 ms) | 100 ms (150 ms) | 6 ms (25 ms) | 7 ms (58 ms) |
| Jump to the end | 15 ms | 110 ms | 26 ms | 885 ms |
| Typing at the end: key to screen, median (95%) | 4 ms (4 ms) | no reaction in 20 s | 6 ms (15 ms) | 7 ms (36 ms) |
| Find a phrase near the end | 15 ms | not measured | 14 ms | 148 ms |
| Replace all | 9.4 s | not measured | 21.6 s | 1.2 s |
| Save | 3.3 s | not measured | 2.0 s | 281 ms |
| Memory after loading | 96 MB (editor 35 + TissDB 62) | 696 MB | 342 MB | 154 MB |
| Memory after replace all | 103 MB (editor 34 + TissDB 69) | not measured | 463 MB | 163 MB |
