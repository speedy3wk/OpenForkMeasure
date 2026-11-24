#!/usr/bin/env python3
"""Checks Qt Linguist catalogs (.ts) for translation problems.

Usage: check-translation-catalog.py FILE.ts [FILE.ts ...]

Reported per message: empty or unfinished translation, different %1..%9 / %n
placeholders, HTML tags of the source missing in the translation, different
leading or trailing whitespace, different number of line breaks. Typographic
quotes and numeric entities are not compared. Exit code 1 if any problem is
found, 2 on unreadable input. A translation identical to a source sentence
(two or more words of four lowercase letters) counts as untranslated.
"""
import re
import sys
import xml.etree.ElementTree as ET
from collections import Counter

PLACEHOLDER = re.compile(r"%(?:[1-9]|n)")
TAG = re.compile(r"</?[A-Za-z][^>]*>")
WORD = re.compile(r"[a-z]{4,}")


def tags(text):
    return Counter(" ".join(tag.split()) for tag in TAG.findall(text))


def text_problems(source, translation):
    problems = []
    if set(PLACEHOLDER.findall(source)) != set(PLACEHOLDER.findall(translation)):
        problems.append("placeholders differ (source %s, translation %s)" % (
            sorted(set(PLACEHOLDER.findall(source))), sorted(set(PLACEHOLDER.findall(translation)))))
    missing = tags(source) - tags(translation)
    if missing:
        problems.append("HTML tags missing: " + " ".join(sorted(missing.elements())))
    if source[:len(source) - len(source.lstrip())] != translation[:len(translation) - len(translation.lstrip())]:
        problems.append("leading whitespace differs")
    if source[len(source.rstrip()):] != translation[len(translation.rstrip()):]:
        problems.append("trailing whitespace differs")
    if source.count("\n") != translation.count("\n"):
        problems.append("line break count differs (source %d, translation %d)" % (
            source.count("\n"), translation.count("\n")))
    return problems


def check(path):
    tree = ET.parse(path)
    count = 0
    for context in tree.getroot().iter("context"):
        name = context.findtext("name", "")
        for message in context.iter("message"):
            source = message.findtext("source", "")
            translation = message.find("translation")
            label = "%s: %s/%s" % (path, name, source if len(source) <= 60 else source[:57] + "...")
            if translation is None:
                print(label + ": no translation element")
                count += 1
                continue
            forms = [form.text or "" for form in translation.findall("numerusform")]
            if not forms:
                forms = [translation.text or ""]
            if translation.get("type") in ("unfinished", "vanished", "obsolete") or not all(f.strip() for f in forms):
                print(label + ": empty or unfinished translation")
                count += 1
                continue
            for form in forms:
                if form == source and len(WORD.findall(source)) >= 2:
                    print(label + ": translation equals the source")
                    count += 1
                for problem in text_problems(source, form):
                    print(label + ": " + problem)
                    count += 1
    return count


def main(paths):
    if not paths:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    problems = 0
    for path in paths:
        try:
            problems += check(path)
        except (OSError, ET.ParseError) as error:
            print("%s: %s" % (path, error), file=sys.stderr)
            return 2
    if problems:
        print("%d problem(s)" % problems, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
