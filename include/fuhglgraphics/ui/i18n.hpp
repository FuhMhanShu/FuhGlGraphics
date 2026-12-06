#pragma once

/// @file i18n.hpp
/// @brief UI translations (English default, German). The English text is the key: tr() maps it to
/// the current language, retranslate() re-texts an existing widget tree in place (menus, panel and
/// tab titles, labels, buttons, check boxes, placeholders). Text that is not in the table (user
/// data, log lines, anything dynamic) is left as it is. The bitmap font draws the German letters
/// (see font.hpp), so the table holds real UTF-8 umlauts.

#include <string>
#include <string_view>

namespace fuhglgraphics::ui {

class Widget;

enum class Language { English, German };

Language language();
void setLanguage(Language l);
/// @brief "en" / "english" / "de" / "deutsch" (case-insensitive). False for anything else.
bool parseLanguage(std::string_view code, Language& out);
const char* languageCode(Language l); ///< "en" / "de"

/// @brief The English text in the current language (itself when untranslated).
std::string tr(const std::string& english);
/// @brief A text that is either the English original or its translation, re-expressed in the
/// current language (unchanged when unknown).
std::string retranslated(const std::string& text);
/// @brief Re-texts `root` and all its descendants (see file comment).
void retranslate(Widget& root);
/// @brief The translation table size (tests).
int translationCount();

} // namespace fuhglgraphics::ui
