# Translating smooly

Choose a language in **General → Language**. System uses the first supported UI language and falls back to English. The app reloads the settings window and tray menu when you change languages.

## Improve a translation

1. Open the matching file in [src/app/i18n](../src/app/i18n). For example, Dutch uses `nl.json` and Simplified Chinese uses `zh_CN.json`.
2. Edit the value on the right. Keep the English key on the left. Preserve placeholders such as `%1`, line breaks, markup, keyboard shortcuts and command names. Placeholders may move to suit the language.
3. Run `python3 tools/i18n.py --check` from the repository root. After building, run `ctest --test-dir build -R i18n --output-on-failure`.
4. Rebuild and check the affected page at the minimum window width. Include the page name and a screenshot of any clipping in the pull request. Remove personal names and paths first.

Use familiar terms from mouse and operating system settings. For example, a notch means one physical step of the mouse wheel. In the preview, Precision is a preset, while the checkbox controls slow wheel turns. The key `preset::Precision` applies only to that preset. Translate just the visible word.

## Add a language

1. Append the locale code and native display name to `kLanguages` in [i18n.h](../src/app/i18n.h). Keep existing entries in order because settings store their indexes. For a new regional variant, update `systemCode()` in [i18n.cpp](../src/app/i18n.cpp).
2. Create `src/app/i18n/<code>.json` containing `{}`. Run `python3 tools/i18n.py` to populate the keys. Fill all empty values. CMake automatically bundles the file.
3. Run the checks above. Try switching from English and back, including the tray menu.

## Add interface text

Use `qsTr("Text")` in QML or `T("Text")` in the Qt frontend. When a word has a separate meaning, use a stable hint such as `qsTr("Precision", "preset")`. Keep literals on a single source line. For delayed C++ lookup, register the English literal with `I18N_NOOP`.

Run `python3 tools/i18n.py` after editing source text. It regenerates `strings.json` and synchronizes all language files, including removing obsolete keys. Review the diff and fill new entries before committing. Never translate user data, executable paths, or commands.
