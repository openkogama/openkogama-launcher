#include "core/i18n.h"
#include "core/resources.h"
#include "core/util.h"

#include <glib.h>

#include <cstdlib>
#include <unordered_map>

namespace {

struct Entry {
    std::string singular;
    std::vector<std::string> plurals;
    bool numerus = false;
};

// Map: context + '\x1f' + source -> Entry
std::unordered_map<std::string, Entry> g_catalog;
std::string g_activeLang = "en";

std::string makeKey(std::string_view ctx, std::string_view src) {
    std::string k;
    k.reserve(ctx.size() + 1 + src.size());
    k.append(ctx);
    k.push_back('\x1f');
    k.append(src);
    return k;
}

int pluralIndex(const std::string &lang, int n) {
    int absN = n < 0 ? -n : n;
    std::string base = Util::toLower(lang);
    auto sep = base.find_first_of("_-");
    if (sep != std::string::npos) base.resize(sep);

    if (base == "tr") {
        return absN == 1 ? 0 : 1;
    }
    if (base == "fr") {
        return absN > 1 ? 1 : 0;
    }
    if (base == "pl") {
        if (absN == 1) return 0;
        int mod10 = absN % 10;
        int mod100 = absN % 100;
        if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14)) return 1;
        return 2;
    }
    if (base == "ru") {
        int mod10 = absN % 10;
        int mod100 = absN % 100;
        if (mod10 == 1 && mod100 != 11) return 0;
        if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14)) return 1;
        return 2;
    }
    // English, Spanish, default Germanic/Romance
    return absN == 1 ? 0 : 1;
}

struct TsParseState {
    std::string currentContext;
    bool inContext = false;
    bool inContextName = false;
    bool inMessage = false;
    bool inSource = false;
    bool inTranslation = false;
    bool inNumerusForm = false;
    bool messageNumerus = false;
    bool translationUnfinished = false;
    std::string source;
    std::string translation;
    std::string numerusBuf;
    std::vector<std::string> numerusForms;
    std::unordered_map<std::string, Entry> *out = nullptr;
};

void tsStartElement(GMarkupParseContext *, const gchar *elementName,
                    const gchar **attributeNames, const gchar **attributeValues,
                    gpointer userData, GError **) {
    auto *st = static_cast<TsParseState *>(userData);
    std::string_view name(elementName);
    if (name == "context") {
        st->inContext = true;
        st->currentContext.clear();
    } else if (name == "name" && st->inContext && !st->inMessage) {
        st->inContextName = true;
        st->currentContext.clear();
    } else if (name == "message" && st->inContext) {
        st->inMessage = true;
        st->messageNumerus = false;
        st->translationUnfinished = false;
        st->source.clear();
        st->translation.clear();
        st->numerusForms.clear();
        for (int i = 0; attributeNames && attributeNames[i]; ++i) {
            if (std::string_view(attributeNames[i]) == "numerus" &&
                std::string_view(attributeValues[i]) == "yes") {
                st->messageNumerus = true;
            }
        }
    } else if (name == "source" && st->inMessage) {
        st->inSource = true;
        st->source.clear();
    } else if (name == "translation" && st->inMessage) {
        st->inTranslation = true;
        st->translation.clear();
        st->translationUnfinished = false;
        for (int i = 0; attributeNames && attributeNames[i]; ++i) {
            if (std::string_view(attributeNames[i]) == "type") {
                std::string_view val(attributeValues[i]);
                if (val == "unfinished" || val == "vanished" || val == "obsolete") {
                    st->translationUnfinished = true;
                }
            }
        }
    } else if (name == "numerusform" && st->inTranslation) {
        st->inNumerusForm = true;
        st->numerusBuf.clear();
    }
}

void tsEndElement(GMarkupParseContext *, const gchar *elementName,
                  gpointer userData, GError **) {
    auto *st = static_cast<TsParseState *>(userData);
    std::string_view name(elementName);
    if (name == "context") {
        st->inContext = false;
        st->currentContext.clear();
    } else if (name == "name" && st->inContextName) {
        st->inContextName = false;
    } else if (name == "source" && st->inSource) {
        st->inSource = false;
    } else if (name == "numerusform" && st->inNumerusForm) {
        st->inNumerusForm = false;
        st->numerusForms.push_back(st->numerusBuf);
    } else if (name == "translation" && st->inTranslation) {
        st->inTranslation = false;
    } else if (name == "message" && st->inMessage) {
        st->inMessage = false;
        if (!st->translationUnfinished && !st->source.empty()) {
            Entry e;
            e.numerus = st->messageNumerus;
            if (e.numerus && !st->numerusForms.empty()) {
                e.plurals = st->numerusForms;
                bool anyNonEmpty = false;
                for (const auto &p : e.plurals) {
                    if (!p.empty()) { anyNonEmpty = true; break; }
                }
                if (anyNonEmpty) {
                    (*st->out)[makeKey(st->currentContext, st->source)] = std::move(e);
                }
            } else if (!st->translation.empty()) {
                e.singular = st->translation;
                (*st->out)[makeKey(st->currentContext, st->source)] = std::move(e);
            }
        }
    }
}

void tsText(GMarkupParseContext *, const gchar *text, gsize textLen,
            gpointer userData, GError **) {
    auto *st = static_cast<TsParseState *>(userData);
    if (st->inContextName) {
        st->currentContext.append(text, textLen);
    } else if (st->inSource) {
        st->source.append(text, textLen);
    } else if (st->inNumerusForm) {
        st->numerusBuf.append(text, textLen);
    } else if (st->inTranslation) {
        st->translation.append(text, textLen);
    }
}

bool parseTsXml(std::string_view xml, std::unordered_map<std::string, Entry> &target) {
    if (xml.empty()) return false;
    // GMarkupParser rejects <!DOCTYPE ...> declarations, so strip any DOCTYPE line.
    std::string cleaned(xml);
    auto docPos = cleaned.find("<!DOCTYPE");
    if (docPos != std::string::npos) {
        auto endPos = cleaned.find('>', docPos);
        if (endPos != std::string::npos) {
            cleaned.erase(docPos, endPos - docPos + 1);
        }
    }
    TsParseState state;
    state.out = &target;
    GMarkupParser parser{};
    parser.start_element = tsStartElement;
    parser.end_element = tsEndElement;
    parser.text = tsText;
    GMarkupParseContext *ctx = g_markup_parse_context_new(&parser, static_cast<GMarkupParseFlags>(0), &state, nullptr);
    GError *err = nullptr;
    gboolean ok = g_markup_parse_context_parse(ctx, cleaned.data(), static_cast<gssize>(cleaned.size()), &err);
    if (ok) ok = g_markup_parse_context_end_parse(ctx, &err);
    if (err) g_error_free(err);
    g_markup_parse_context_free(ctx);
    return ok == TRUE;
}

std::string detectSystemLang() {
    for (const char *env : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char *val = std::getenv(env);
        if (val && *val && std::string_view(val) != "C" && std::string_view(val) != "POSIX") {
            std::string s(val);
            auto dot = s.find('.');
            if (dot != std::string::npos) s.resize(dot);
            auto at = s.find('@');
            if (at != std::string::npos) s.resize(at);
            return s;
        }
    }
    return "en";
}

} // namespace

namespace I18n {

void load(const std::string &langCode) {
    g_catalog.clear();
    // Always load English plurals first as fallback
    std::string enXml = Resources::text("/i18n/launcher_en.ts");
    if (!enXml.empty()) parseTsXml(enXml, g_catalog);

    std::string chosen = langCode.empty() ? detectSystemLang() : langCode;
    g_activeLang = chosen.empty() ? "en" : chosen;

    if (Util::equalsI(g_activeLang, "en") || Util::startsWithI(g_activeLang, "en_") || Util::startsWithI(g_activeLang, "en-")) {
        return;
    }

    // Try exact match, then base language code
    std::string exact = Util::replaceAll(g_activeLang, "-", "_");
    std::string xml = Resources::text("/i18n/launcher_" + exact + ".ts");
    if (xml.empty()) {
        std::string base = exact;
        auto sep = base.find('_');
        if (sep != std::string::npos) base.resize(sep);
        xml = Resources::text("/i18n/launcher_" + base + ".ts");
    }
    if (!xml.empty()) {
        parseTsXml(xml, g_catalog);
    }
}

std::string activeLanguage() {
    return g_activeLang;
}

std::string tr(std::string_view context, std::string_view source) {
    auto it = g_catalog.find(makeKey(context, source));
    if (it != g_catalog.end()) {
        if (!it->second.singular.empty()) return it->second.singular;
        if (!it->second.plurals.empty() && !it->second.plurals[0].empty()) return it->second.plurals[0];
    }
    return std::string(source);
}

std::string trn(std::string_view context, std::string_view source, int n) {
    std::string result(source);
    auto it = g_catalog.find(makeKey(context, source));
    if (it != g_catalog.end()) {
        if (it->second.numerus && !it->second.plurals.empty()) {
            int idx = pluralIndex(g_activeLang, n);
            if (idx >= static_cast<int>(it->second.plurals.size())) {
                idx = static_cast<int>(it->second.plurals.size()) - 1;
            }
            if (idx >= 0 && !it->second.plurals[static_cast<size_t>(idx)].empty()) {
                result = it->second.plurals[static_cast<size_t>(idx)];
            }
        } else if (!it->second.singular.empty()) {
            result = it->second.singular;
        }
    }
    return Util::replaceAll(result, "%n", std::to_string(n));
}

std::string fmt(std::string_view pattern, const std::vector<std::string> &args) {
    std::string out;
    out.reserve(pattern.size() + 32);
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() &&
            pattern[i + 1] >= '1' && pattern[i + 1] <= '9') {
            size_t idx = static_cast<size_t>(pattern[i + 1] - '1');
            if (idx < args.size()) {
                out.append(args[idx]);
                ++i;
                continue;
            }
        }
        out.push_back(pattern[i]);
    }
    return out;
}

} // namespace I18n
