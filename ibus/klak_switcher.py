#!/usr/bin/python3
"""IBus engine that fixes words typed with the wrong English/Russian layout."""

import ctypes
import ctypes.util
import glob
import os
import re
import sys

import gi
gi.require_version("IBus", "1.0")
from gi.repository import GLib, IBus


COMPONENT = "ru.serotoninja.Klak.Switcher"
ENGINE = "klak-switcher"
ENGINE_PATH = "/ru/serotoninja/Klak/Switcher/Engine"
LATIN = "`qwertyuiop[]asdfghjkl;'zxcvbnm,./"
CYRILLIC = "ёйцукенгшщзхъфывапролджэячсмитьбю."
TO_RU = str.maketrans(LATIN + LATIN.upper(), CYRILLIC + CYRILLIC.upper())
TO_EN = str.maketrans(CYRILLIC + CYRILLIC.upper(), LATIN + LATIN.upper())


class SpellDictionary:
    def __init__(self, locale):
        library = ctypes.util.find_library("hunspell-1.7") or ctypes.util.find_library("hunspell")
        if not library:
            raise RuntimeError("libhunspell is unavailable")
        self.lib = ctypes.CDLL(library)
        self.lib.Hunspell_create.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        self.lib.Hunspell_create.restype = ctypes.c_void_p
        self.lib.Hunspell_spell.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        self.lib.Hunspell_spell.restype = ctypes.c_int
        self.lib.Hunspell_destroy.argtypes = [ctypes.c_void_p]

        roots = os.environ.get("KLAK_HUNSPELL_PATHS",
                               "/usr/share/hunspell:/usr/share/myspell").split(os.pathsep)
        aff = next((p for root in roots
                    for p in glob.glob(os.path.join(root, locale + ".aff"))), None)
        if not aff:
            raise RuntimeError("Hunspell dictionary is missing: " + locale)
        dic = aff[:-4] + ".dic"
        with open(aff, "rb") as stream:
            match = re.search(rb"(?m)^SET\s+(\S+)", stream.read(256))
        self.encoding = match.group(1).decode("ascii") if match else "UTF-8"
        self.handle = self.lib.Hunspell_create(os.fsencode(aff), os.fsencode(dic))
        if not self.handle:
            raise RuntimeError("Cannot load Hunspell dictionary: " + locale)

    def check(self, word):
        try:
            encoded = word.encode(self.encoding)
        except (LookupError, UnicodeEncodeError):
            return False
        return bool(self.lib.Hunspell_spell(self.handle, encoded))

    def close(self):
        if self.handle:
            self.lib.Hunspell_destroy(self.handle)
            self.handle = None


class KlakEngine(IBus.EngineSimple):
    __gtype_name__ = "IBusEngineKlakSwitcher"

    def __init__(self, bus, object_path):
        super().__init__(engine_name=ENGINE,
                         connection=bus.get_connection(),
                         object_path=object_path)
        self.word = ""
        try:
            self.english = SpellDictionary("en_US")
            self.russian = SpellDictionary("ru_RU")
        except Exception as error:
            print("Klak IBus: " + str(error), file=sys.stderr)
            self.english = None
            self.russian = None

    def _resolve_word(self):
        word = self.word
        if len(word) < 2 or not self.english or not self.russian:
            return word

        russian = word.translate(TO_RU)
        if not self.english.check(word) and self.russian.check(russian):
            if word.isupper():
                return russian.upper()
            if word[:1].isupper():
                return russian[:1].upper() + russian[1:]
            return russian

        latin = word.translate(TO_EN)
        if not self.russian.check(word) and self.english.check(latin):
            if word.isupper():
                return latin.upper()
            if word[:1].isupper():
                return latin[:1].upper() + latin[1:]
            return latin
        return word

    def _finish(self, suffix=""):
        if not self.word:
            return
        text = self._resolve_word() + suffix
        self.word = ""
        self.update_preedit_text(IBus.Text.new_from_string(""), 0, False)
        self.commit_text(IBus.Text.new_from_string(text))

    def do_process_key_event(self, keyval, keycode, state):
        if state & IBus.ModifierType.RELEASE_MASK:
            return False

        blocked = (IBus.ModifierType.CONTROL_MASK |
                   IBus.ModifierType.MOD1_MASK |
                   IBus.ModifierType.SUPER_MASK)
        if state & blocked:
            self._finish()
            return False

        if keyval == IBus.KEY_BackSpace:
            if not self.word:
                return False
            self.word = self.word[:-1]
            preedit = IBus.Text.new_from_string(self.word)
            self.update_preedit_text(preedit, len(self.word), bool(self.word))
            return True

        if keyval in (IBus.KEY_Return, IBus.KEY_KP_Enter, IBus.KEY_Tab):
            self._finish()
            return False

        char_code = IBus.keyval_to_unicode(keyval)
        char = chr(char_code) if char_code else ""
        if char.isascii() and char.isalpha():
            self.word += char
            preedit = IBus.Text.new_from_string(self.word)
            self.update_preedit_text(preedit, len(self.word), True)
            return True

        if self.word and char and char.isprintable():
            self._finish(char)
            return True

        self._finish()
        return False

    def do_reset(self):
        self._finish()


class KlakFactory(IBus.Factory):
    __gtype_name__ = "IBusFactoryKlakSwitcher"

    def __init__(self, bus):
        self.bus = bus
        self.instance = 0
        super().__init__(connection=bus.get_connection(), object_path=IBus.PATH_FACTORY)

    def do_create_engine(self, engine_name):
        if engine_name != ENGINE:
            return None
        self.instance += 1
        return KlakEngine(self.bus, ENGINE_PATH + str(self.instance))


def print_engine_xml():
    print("""<?xml version='1.0' encoding='UTF-8'?>
<engines>
  <engine>
    <name>klak-switcher</name>
    <language>ru</language>
    <license>CC0-1.0</license>
    <author>Клак</author>
    <icon>ru.serotoninja.Klak</icon>
    <layout>us</layout>
    <longname>Клак — автопереключатель</longname>
    <description>Исправляет русские и английские слова, набранные в другой раскладке</description>
    <rank>80</rank>
    <symbol>Кл</symbol>
  </engine>
</engines>""")


def run_engine():
    bus = IBus.Bus()
    loop = GLib.MainLoop()
    bus.connect("disconnected", lambda *_: loop.quit())
    factory = KlakFactory(bus)
    bus.request_name(COMPONENT, 0)
    loop.run()


def main():
    if "--xml" in sys.argv:
        print_engine_xml()
        return 0
    if "--ibus" in sys.argv:
        run_engine()
        return 0

    bus = IBus.Bus()
    component = IBus.Component(
        name=COMPONENT,
        description="Клак — автопереключатель раскладки",
        version="0.4.0",
        license="CC0-1.0",
        author="Клак",
        homepage="",
        command_line="/usr/libexec/ibus-engine-klak --ibus",
        textdomain="klak")
    component.add_engine(IBus.EngineDesc(
        name=ENGINE,
        longname="Клак — автопереключатель",
        description="Исправляет слова, набранные в другой раскладке",
        language="ru",
        license="CC0-1.0",
        author="Клак",
        icon="ru.serotoninja.Klak",
        layout="us",
        rank=80,
        symbol="Кл"))
    bus.register_component(component)
    loop = GLib.MainLoop()
    bus.connect("disconnected", lambda *_: loop.quit())
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
