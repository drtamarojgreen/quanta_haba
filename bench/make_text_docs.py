#!/usr/bin/env python3
"""Writes plain-text documents for the large-document benchmark: paragraphs of made-up sentences with a
chapter heading every 60 paragraphs and about one misspelt word in 100. The same size always gives the same text.

  python3 bench/make_text_docs.py OUTPUT_DIR [MEGABYTES ...]     (default: 1 10 50)
"""
import os
import random
import sys

SMALL = ("the a of and to in is that for it as was with be by on not but at are this have from or had an they "
         "which one you were all there would their we has been when who will no more if out so said what up its "
         "about into than them can only other time new some these two may first then do any like now over such our").split()
LARGE = ("garden greenhouse seedling harvest meadow orchard river mountain valley forest morning evening winter "
         "summer autumn spring weather journey village market kitchen window lantern library chapter paragraph "
         "sentence language grammar editor document printer notebook pencil drawing canvas colour pattern texture "
         "engine builder carpenter teacher student musician painter traveller neighbour letter message answer "
         "question measure balance distance direction surface shadow silver copper timber harbour island bridge "
         "railway station platform ticket bicycle engineer machine system network database archive record history "
         "careful patient quiet gentle bright simple steady curious ancient modern distant familiar ordinary useful "
         "remember discover imagine describe arrange prepare collect deliver consider continue gather repair measure "
         "slowly quickly carefully together sometimes usually perhaps almost already beyond between through during").split()


def misspell(word, rng):
    i = rng.randrange(1, len(word) - 2)
    return word[:i] + word[i + 1] + word[i] + word[i + 2:]


def write(path, size):
    rng = random.Random(42)
    written = paragraphs = 0
    with open(path, "w", encoding="ascii", newline="\n") as f:
        while written < size:
            if paragraphs % 60 == 0:
                text = f"Chapter {paragraphs // 60 + 1}: The {rng.choice(LARGE)} and the {rng.choice(LARGE)}\n\n"
            else:
                sentences = []
                for _ in range(rng.randint(3, 8)):
                    words = [rng.choice(SMALL if rng.random() < 0.5 else LARGE) for _ in range(rng.randint(6, 18))]
                    if rng.random() < 0.12:
                        i = rng.randrange(len(words))
                        if len(words[i]) > 5:
                            words[i] = misspell(words[i], rng)
                    words[0] = words[0].capitalize()
                    sentences.append(" ".join(words) + ".")
                text = " ".join(sentences) + "\n\n"
            paragraphs += 1
            f.write(text)
            written += len(text)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    os.makedirs(sys.argv[1], exist_ok=True)
    for mb in sys.argv[2:] or ["1", "10", "50"]:
        write(os.path.join(sys.argv[1], f"text_{mb}mb.txt"), int(float(mb) * 1000000))
