"""
i18n.py - internationalization for the Haba editor.

gettext-style lookups: UI code wraps English source text in ``tr("...")``.
Catalogs live in ``locales/<code>.json`` and map English text to the
translation; anything missing falls back to English, so partially translated
catalogs are safe. ``N_("...")`` marks strings that are translated later
(e.g. names stored in lists) so the catalog checker can find them.

Placeholders use str.format syntax and must be kept in translations:
    tr("Saved {name}").format(name=path)
"""

import json
import locale
import os

LOCALE_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "locales")

# Language code -> native display name (shown in Settings).
LANGUAGES = {
    "en": "English",
    "es": "Español",
    "fr": "Français",
    "de": "Deutsch",
    "ja": "日本語",
}
DEFAULT_LANGUAGE = "en"

_catalog = {}
_language = DEFAULT_LANGUAGE


def N_(text):
    """Marks text for translation without translating it now."""
    return text


def tr(text):
    """Returns the translation of `text` in the current language (or `text`)."""
    return _catalog.get(text, text) if _catalog else text


def current_language():
    return _language


def load_catalog(code):
    """Returns the catalog dict for a language code ({} for English or when missing)."""
    if code == DEFAULT_LANGUAGE:
        return {}
    path = os.path.join(LOCALE_DIR, f"{code}.json")
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return {}
    return {k: v for k, v in data.items() if isinstance(k, str) and isinstance(v, str) and v and not k.startswith("@")}


def set_language(code):
    """Activates a language; unknown codes fall back to English. Returns the active code."""
    global _catalog, _language
    if code not in LANGUAGES:
        code = DEFAULT_LANGUAGE
    _catalog = load_catalog(code)
    _language = code
    return code


def detect_system_language():
    """Best guess from LANGUAGE / LC_ALL / LC_MESSAGES / LANG or the OS locale."""
    candidates = [os.environ.get(v, "") for v in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG")]
    try:
        candidates.append(locale.getlocale()[0] or "")
    except (ValueError, TypeError):
        pass
    for value in candidates:
        for part in value.split(":"):
            code = part.split(".")[0].split("_")[0].split("-")[0].lower()
            if code in LANGUAGES:
                return code
    return DEFAULT_LANGUAGE
