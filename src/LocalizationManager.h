#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>

class LocalizationManager {
public:
    static LocalizationManager& GetInstance();

    void Initialize(const std::wstring& baseDir = L"");
    void SetLanguage(const std::wstring& langCode);

    std::wstring Get(const std::wstring& key, const std::wstring& fallback = L"") const;
    std::wstring GetEffectiveLanguage() const;
    std::wstring GetWindowsDisplayLanguage() const;

    static std::wstring FormatString(std::wstring tmpl, const std::wstring& arg) {
        size_t pos = tmpl.find(L"%s");
        if (pos != std::wstring::npos) {
            tmpl.replace(pos, 2, arg);
        }
        return tmpl;
    }

    static std::wstring FormatPercent(std::wstring tmpl, int value) {
        size_t pos = tmpl.find(L"%d");
        if (pos != std::wstring::npos) {
            std::wstring valStr = std::to_wstring(value);
            tmpl.replace(pos, 2, valStr);
        }
        size_t pctPos = 0;
        while ((pctPos = tmpl.find(L"%%", pctPos)) != std::wstring::npos) {
            tmpl.replace(pctPos, 2, L"%");
            pctPos += 1;
        }
        return tmpl;
    }

    struct LanguageItem {
        std::wstring code;        // "default", "en-US", "hu-HU", etc.
        std::wstring displayName; // "Follow Windows", "English (United States)", etc.
    };

    std::vector<LanguageItem> GetAvailableLanguages() const;

private:
    LocalizationManager();
    ~LocalizationManager() = default;

    void ScanLanguageFiles();
    bool LoadLanguageFile(const std::wstring& filePath,
                          std::unordered_map<std::wstring, std::wstring>& targetMap,
                          std::wstring& outCode,
                          std::wstring& outName);
    void LoadBuiltInDefaults();

    mutable std::recursive_mutex m_mutex;
    std::wstring m_langDir;
    std::wstring m_configuredLang; // "default", "en-US", etc.
    std::wstring m_effectiveLang;  // actual loaded lang, e.g. "en-US"

    std::unordered_map<std::wstring, std::wstring> m_strings;
    std::unordered_map<std::wstring, std::wstring> m_fallbackStrings; // en-US baseline
    std::vector<LanguageItem> m_availableLanguages;
};

#define g_Loc LocalizationManager::GetInstance()
