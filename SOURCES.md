# Звуковые источники и лицензии

Все использованные внешние записи выпущены под CC0 1.0 Universal. Их можно копировать, изменять и распространять в приложениях; указание авторства не обязательно. Ссылки сохранены здесь для подтверждения происхождения и в благодарность авторам. Оригинальные файлы и архив клавишного набора лежат в `assets/original/`; темы в `themes/` — обработанные производные WAV.

## Темы из записей

### Живая машинка · CC0

- Cassie-OrbitGames, [Typewriter sounds — OpenGameArt](https://opengameart.org/content/typewriter-sounds), CC0. Скачать оригиналы: `assets/original/oga-typewriter/typewriter1.wav` … `typewriter8.wav`. Эти восемь коротких записей служат случайными вариантами клавиш и звуком Enter.
- BMacZero, [Mechanical Sounds — OpenGameArt](https://opengameart.org/content/mechanical-sounds), CC0; автор допускает необязательное указание авторства Brian MacIntosh. `typewriter.wav` используется как основной сэмпл, `lightclunk1.wav` — как пробел, `squeakyclick1.wav` — как Backspace.

### Cherry KC 1000 · 32 варианта

- Unicae Games, [Keyboard Soundpack #1 — OpenGameArt](https://opengameart.org/content/keyboard-soundpack-1-typing-and-single-keystrokes), CC0. В архиве `assets/original/oga-keyboard/unicae_games_keyboard_soundpack_1.zip` — 32 одиночных нажатия и более длинные записи набора. Автор указывает клавиатуру Cherry KC 1000 и запись на Shure SM7B. Тема использует 32 коротких `Single Keys/keypress-*.wav` как случайные варианты букв.

### Мягкий UI-клик · CC0

- Mildly Useless, [Typing Tick](https://mildlyuseless.com/res/ui-typing-tick), CC0 1.0. Короткий сгенерированный щелчок, предложенный автором для приложений, терминалов и клавиатурного ввода. Оригинал: `assets/original/mildlyuseless/ui-typing-tick.wav`.

## Переработка

`tools/build_themes.py` преобразует исходники в WAV PCM mono, 16-bit, 44.1 kHz, обрезает цифровую тишину и нормализует уровень. Исходники не перезаписываются. Внешние записи и сгенерированный Typing Tick остаются CC0; код Клак посвящён общественному достоянию по CC0 1.0 Universal, см. `LICENSE`.

Дата загрузки: 2026-11-23.

## Словари автопереключателя

Для распознавания слов RPM использует установленные в системе словари Hunspell `en_US` и `ru_RU`. Пакет Fedora `hunspell-ru` содержит словарь Александра Лебедева под лицензией BSD-3-Clause-Modification; копия лицензии включена в `packaging/licenses/hunspell-ru-LICENSE`. Сами словари не скопированы в проект: RPM устанавливает пакеты `hunspell-en-US` и `hunspell-ru` как зависимости.
