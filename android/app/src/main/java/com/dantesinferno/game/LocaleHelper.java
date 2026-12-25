package com.dantesinferno.game;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.LocaleList;

import java.util.Locale;

/**
 * Manages the launcher UI language preference independently from the Xbox 360
 * in-game language (PREF_GAME_LANGUAGE_IDX).
 */
public final class LocaleHelper {

    public static final String PREF_LAUNCHER_LANGUAGE = "launcher_language";

    public static final String LANG_AUTO = "auto";
    public static final String LANG_EN = "en";
    public static final String LANG_ES = "es";
    public static final String LANG_PT = "pt";
    public static final String LANG_RU = "ru";

    // Order must match R.array.launcher_language_options.
    public static final String[] SUPPORTED_CODES = {
        LANG_AUTO,
        LANG_EN,
        LANG_ES,
        LANG_PT,
        LANG_RU
    };

    private LocaleHelper() {}

    public static String getSelectedLanguage(Context context) {
        if (context == null) return LANG_AUTO;
        SharedPreferences prefs = context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
        String code = prefs.getString(PREF_LAUNCHER_LANGUAGE, LANG_AUTO);
        return normalizeCode(code);
    }

    public static void setSelectedLanguage(Context context, String code) {
        if (context == null) return;
        String normalized = normalizeCode(code);
        context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putString(PREF_LAUNCHER_LANGUAGE, normalized)
               .commit();
    }

    public static int indexForLanguage(String code) {
        String normalized = normalizeCode(code);
        for (int i = 0; i < SUPPORTED_CODES.length; i++) {
            if (SUPPORTED_CODES[i].equals(normalized)) return i;
        }
        return 0;
    }

    public static String languageForIndex(int index) {
        if (index < 0 || index >= SUPPORTED_CODES.length) return LANG_AUTO;
        return SUPPORTED_CODES[index];
    }

    public static String getShortBadgeLabel(Context context) {
        String selected = getSelectedLanguage(context);
        String code = selected;
        if (LANG_AUTO.equals(selected) && context != null) {
            LocaleList locales = context.getResources().getConfiguration().getLocales();
            if (locales != null && !locales.isEmpty()) {
                String active = locales.get(0).getLanguage();
                if (active != null) {
                    active = active.toLowerCase(Locale.US);
                    if (active.startsWith("es")) code = LANG_ES;
                    else if (active.startsWith("pt")) code = LANG_PT;
                    else if (active.startsWith("ru")) code = LANG_RU;
                    else code = LANG_EN;
                }
            } else {
                code = LANG_EN;
            }
        }
        return code.toUpperCase(Locale.US);
    }

    public static Context wrap(Context context) {
        if (context == null) return null;
        String lang = getSelectedLanguage(context);
        if (LANG_AUTO.equals(lang)) {
            return context;
        }
        Locale locale = new Locale(lang);
        Configuration config = new Configuration(context.getResources().getConfiguration());
        config.setLocale(locale);
        config.setLocales(new LocaleList(locale));
        config.setLayoutDirection(locale);
        return context.createConfigurationContext(config);
    }

    private static String normalizeCode(String code) {
        if (code == null) return LANG_AUTO;
        String lower = code.trim().toLowerCase(Locale.US);
        for (String supported : SUPPORTED_CODES) {
            if (supported.equals(lower)) return supported;
        }
        return LANG_AUTO;
    }
}
