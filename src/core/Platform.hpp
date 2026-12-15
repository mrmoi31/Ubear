// Services spécifiques à la plateforme (vibration, cycle de vie Android).
#pragma once
#include <string>

namespace platform {
void vibrate(int milliseconds);
void shutdown();

// Notifications locales (programmées sur l'appareil, sans serveur).
void requestNotifications();      // autorisation : Android 13+ et iOS
void scheduleNotification(int id, long long delaySec, const char* title, const char* text); // id 1..31
void cancelNotifications();       // annule celles prévues et efface celles affichées

// Statistiques : le lot est écrit sur disque puis envoyé (POST JSON) en tâche de fond,
// renvoyé plus tard si le réseau manque. PC : affiché dans la console.
void sendAnalytics(const char* url, const char* body);

// Achats intégrés : Google Play Billing (Billing.java) / StoreKit (rcore_ios.m).
// PC : achat simulé, crédité tout de suite. Les résultats arrivent par iapPoll().
struct IapEvent {
    enum Kind { Price, Purchased, Pending, Failed } kind = Failed;
    std::string sku;
    std::string data;   // Price : prix formaté ; Purchased : jeton pour iapFinish ; Failed : "cancel" ou code
};
void iapStart(const char* const* skus, int count);   // connexion, prix, achats payés mais pas livrés
void iapBuy(const char* sku);                         // ouvre la fenêtre de paiement du store
bool iapPoll(IapEvent& e);
void iapFinish(const std::string& token, bool consumable);   // après crédit + sauvegarde
void iapRestore();

// Publicités : AdMob (Ads.java sur Android, rcore_ios.m sur iOS), avec le consentement RGPD de Google (UMP).
// PC : pub simulée (1,5 s, récompense donnée). Les résultats arrivent par adsPoll().
struct AdEvent {
    // Reward : regardée jusqu'au bout ; Failed : aucune pub prête ; Opened : pub à l'écran (iOS seulement).
    enum Kind { Reward, Closed, Failed, Opened } kind = Failed;   // ordre utilisé par rcore_ios.m
};
void adsStart(const char* interstitialId, const char* rewardedId);   // consentement puis préchargement
void adsShow(bool rewarded);
bool adsPoll(AdEvent& e);
bool adsPrivacyRequired();   // RGPD : le joueur doit pouvoir revoir son choix (bouton dans Options)
void adsPrivacyForm();

// Faux si une autre appli joue de la musique (Spotify, Deezer, appel…).
void initAudioFocus();
bool allowGameMusic();

// Appelé par raylib (rcore_android.c) quand l'appli perd / regagne le focus.
// Le jeu y branche la mise en pause de la musique et du service.
using FocusCallback = void (*)(bool focused);
void setFocusCallback(FocusCallback cb);
}
