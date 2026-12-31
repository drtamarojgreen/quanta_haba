"""
settings.py - persistent user preferences (colour theme, language).

Stored as JSON in ~/.quanta_haba/settings.json (the directory already used for
OAuth profiles). Set QUANTA_HABA_CONFIG_DIR to use another directory, e.g. in tests.
"""

import json
import os

try:
    from . import i18n, themes
except ImportError:
    import i18n
    import themes


def config_dir():
    return os.environ.get("QUANTA_HABA_CONFIG_DIR") or os.path.join(os.path.expanduser("~"), ".quanta_haba")


class Settings:
    FILENAME = "settings.json"

    def __init__(self, path=None):
        self.path = path or os.path.join(config_dir(), self.FILENAME)
        self.values = self.defaults()
        self.load()

    @staticmethod
    def defaults():
        return {"theme": themes.DEFAULT_THEME, "language": i18n.detect_system_language()}

    # ---- typed accessors (always return valid values)
    @property
    def theme(self):
        value = self.values.get("theme")
        return value if value in themes.THEMES else themes.DEFAULT_THEME

    @theme.setter
    def theme(self, value):
        self.values["theme"] = value if value in themes.THEMES else themes.DEFAULT_THEME

    @property
    def language(self):
        value = self.values.get("language")
        return value if value in i18n.LANGUAGES else i18n.DEFAULT_LANGUAGE

    @language.setter
    def language(self, value):
        self.values["language"] = value if value in i18n.LANGUAGES else i18n.DEFAULT_LANGUAGE

    # ---- persistence
    def load(self):
        try:
            with open(self.path, "r", encoding="utf-8") as f:
                data = json.load(f)
        except (OSError, ValueError):
            return False
        if isinstance(data, dict):
            self.values.update({k: v for k, v in data.items() if isinstance(k, str)})
        return True

    def save(self):
        """Writes atomically; returns False (without raising) if the disk is not writable."""
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            tmp = self.path + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump({"theme": self.theme, "language": self.language, **{
                    k: v for k, v in self.values.items() if k not in ("theme", "language")}}, f, indent=2, ensure_ascii=False)
            os.replace(tmp, self.path)
            return True
        except OSError:
            return False
