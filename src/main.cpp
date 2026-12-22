// Hub Bear — « Livré chaud, ou c'est l'ours qui paie. »
#include "App.hpp"
#include "core/Analytics.hpp"
#include "core/Config.hpp"
#include "core/Locale.hpp"
#include "core/Platform.hpp"
#include "game/Catalog.hpp"
#include "game/Challenges.hpp"
#include "game/Days.hpp"
#include "game/Session.hpp"
#include "screens/Screens.hpp"

#include <raylib.h>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <string>

static App* g_app = nullptr;

App::App() = default;
App::~App() = default;

void App::go(Screen s)
{
    screen = s;
    screenTime = 0.0f;
    confirmReset = false;
    shopScroll = 0.0f;
    if (s == Screen::Shop) { shopSelected.clear(); gastonLine = GetRandomValue(0, 100); }
}

void App::persist() { save::write(save); }

static void syncMusic(bool poll);

void App::applyAudio()
{
    assets.sfxVolume = save.sfxVol;
    if (assets.audioReady) syncMusic(true);
}

void App::vibrate(int ms)
{
    // Mode 2 (importantes) : on saute les petits retours (patte, ramassage, départ de tournée).
    if (save.vibration == 0 || autopilot || (save.vibration == 2 && ms < 50)) return;
    platform::vibrate(ms);
}

void App::notify(const std::string& text)
{
    toastText = text;
    toastTime = 2.2f;
}

void App::startShift()
{
    if (!autopilot) {
        vitality::refresh(save);
        if (save.energy <= 0) {
            int secs = vitality::secondsToNext(save);
            int h = secs / 3600, m = (secs % 3600) / 60;
            notify(TextFormat(L("Barnabé dort encore. Énergie dans %dh%02d.",
                                "Barnaby is still asleep. Energy in %dh%02d."), h, m));
            analytics::track("energy_blocked", {analytics::num("wait_s", secs)});
            return;
        }
        vitality::spend(save);
        persist();
        analytics::track("shift_start", {
            analytics::num("day", save.day), analytics::num("energy_left", save.energy),
            analytics::num("up_skates", save.upgrades[UP_SKATES]), analytics::num("up_brakes", save.upgrades[UP_BRAKES]),
            analytics::num("up_gps", save.upgrades[UP_GPS]), analytics::num("up_bag", save.upgrades[UP_BAG]),
            analytics::num("up_anchor", save.upgrades[UP_ANCHOR]),
            analytics::str("skin", save.equipped[COS_SKIN]), analytics::str("hat", save.equipped[COS_HAT]),
            analytics::str("bag", save.equipped[COS_BAG]), analytics::str("skate", save.equipped[COS_SKATE]),
            analytics::str("trail", save.equipped[COS_TRAIL]),
        });
    }
    session = std::make_unique<Session>(*this);
    go(Screen::Game);
}

void App::finishShift()
{
    lastResult = session->result();
    session.reset();
    go(Screen::Results);
    const ShiftResult& r = lastResult;
    analytics::track("shift_end", {
        analytics::num("day", r.day), analytics::num("duration_s", (int)r.duration),
        analytics::num("deliveries", r.deliveries), analytics::num("quota", r.quota),
        analytics::flag("quota_met", r.quotaMet), analytics::num("failed", r.failed),
        analytics::num("coins_earned", r.coins), analytics::num("best_streak", r.bestStreak),
        analytics::num("regulars", r.regulars), analytics::num("challenges", r.challenges),
        analytics::num("blizzards", r.blizzards), analytics::num("aurora_deliveries", r.auroraDeliveries),
        analytics::flag("time_up", r.timeUp), analytics::flag("quit", r.quit), analytics::flag("record", r.record),
    });
    analytics::flush();
    if (!autopilot && !save.adsRemoved) beginAd(AdSlot::EndShift);
}

void App::beginAd(AdSlot slot)
{
    platform::AdEvent stale;
    while (platform::adsPoll(stale)) {}   // restes d'une pub abandonnée
    adSlot = slot;
    adTime = 0.0f;
    adRewarded = false;
    adOpened = false;
    platform::adsShow(slot != AdSlot::EndShift);   // fin de journée : interstitielle ; sinon récompensée
}

void App::finishAd(bool shown)
{
    static const char* const SLOT[] = {"none", "end_shift", "energy", "gold"};
    if (shown)
        analytics::track("ad_watched", {analytics::str("placement", SLOT[(int)adSlot]), analytics::flag("completed", adRewarded)});
    if (adSlot != AdSlot::EndShift && !adRewarded)
        notify(shown ? L("Pub fermée avant la fin : pas de récompense.", "Ad closed early: no reward.")
                     : L("Aucune pub disponible pour le moment. Réessaie plus tard.", "No ad available right now. Try again later."));
    offers::sync(save);
    if (adRewarded && adSlot == AdSlot::Energy && offers::grantEnergyAd(save))
        notify(L("+5 journées.", "+5 days."));
    else if (adRewarded && adSlot == AdSlot::Gold) {
        int n = offers::grantGoldAd(save);
        if (n > 0) notify(TextFormat(L("+%d pièces.", "+%d coins."), n));
    }
    if (adRewarded) persist();
    adSlot = AdSlot::None;
    adTime = 0.0f;
    adRewarded = false;
    adOpened = false;
}

// Réponses du store (achats intégrés), lues à chaque image.
static void pollPurchases(App& app)
{
    platform::IapEvent e;
    while (platform::iapPoll(e)) {
        int idx = -1;
        for (int i = 0; i < offers::storeCount(); i++)
            if (e.sku == offers::store(i).sku) idx = i;
        if (e.kind == platform::IapEvent::Price) {
            // espaces insécables (« 3,99 € ») absents de la police
            for (const char* nbsp : {"\xC2\xA0", "\xE2\x80\xAF"})
                for (size_t at; (at = e.data.find(nbsp)) != std::string::npos;) e.data.replace(at, std::strlen(nbsp), " ");
            if (idx >= 0) app.iapPrices[e.sku] = e.data;
        } else if (e.kind == platform::IapEvent::Pending) {
            app.notify(L("Paiement en attente : tu seras crédité une fois validé.", "Payment pending: you'll get it once approved."));
        } else if (e.kind == platform::IapEvent::Failed) {
            if (e.data != "cancel") app.notify(L("Achat impossible pour le moment.", "Purchase unavailable right now."));
        } else if (idx >= 0) {   // Purchased
            const StoreOffer& o = offers::store(idx);
            if (offers::buy(app.save, idx)) {   // faux si déjà livré (pubs déjà retirées)
                auto price = app.iapPrices.find(o.sku);
                analytics::track("iap_purchase", {analytics::str("sku", o.sku),
                                                  analytics::str("price", price != app.iapPrices.end() ? price->second : o.price),
                                                  analytics::num("coins", o.coins), analytics::flag("remove_ads", o.removeAds)});
                app.persist();
                app.assets.playSfx(app.assets.coin);
                app.notify(o.removeAds ? L("Pubs retirées. Merci !", "Ads removed. Thank you!")
                                       : TextFormat(L("+%d pièces. Merci !", "+%d coins. Thank you!"), o.coins));
            }
            // Seulement après la sauvegarde : si l'appli meurt avant, le store redonnera l'achat.
            platform::iapFinish(e.data, !o.removeAds);
        }
    }
}

static bool g_appFocused = true;
static bool g_musicOn = false;
static float g_musicPoll = 1.0f;

static void syncMusic(bool poll)
{
    if (!g_app || !g_app->assets.audioReady) return;
    if (poll) g_musicPoll = 1.0f;
    // Pas de musique sous une pub (sur iOS le jeu continue de tourner pendant la vidéo).
    bool want = g_appFocused && g_app->adSlot == AdSlot::None && platform::allowGameMusic() && g_app->save.musicVol > 0.001f;
    if (want && !g_musicOn) {
        PlayMusicStream(g_app->assets.music);
        SetMusicVolume(g_app->assets.music, g_app->save.musicVol);
        g_musicOn = true;
    } else if (!want && g_musicOn) {
        StopMusicStream(g_app->assets.music);
        g_musicOn = false;
    } else if (want) {
        SetMusicVolume(g_app->assets.music, g_app->save.musicVol);
    }
}

// Rappels programmés quand le joueur quitte l'appli, annulés quand il revient.
static void scheduleReminders(App& app)
{
    platform::cancelNotifications();
    vitality::refresh(app.save);
    int full = vitality::secondsToFull(app.save);
    if (full > 0)
        platform::scheduleNotification(1, full, "Hub Bear", L("Énergie au max ! Barnabé est prêt pour une nouvelle journée de livraisons.",
                                                          "Energy full! Barnaby is ready for a new day of deliveries."));

    static const char* const FR[] = {
        "Pénélope a faim. Elle commence à regarder les livreurs concurrents.",
        "Ton cadeau du jour t'attend. Barnabé a déjà chaussé ses rollers.",
        "Gaston a du nouveau en rayon. Pas de remboursement, évidemment.",
        "Le yéti attend sa commande. Il ne dira rien, mais il attend.",
        "La banquise est calme aujourd'hui. Pour l'instant.",
    };
    static const char* const EN[] = {
        "Penelope is hungry. She's starting to look at other couriers.",
        "Your daily gift is waiting. Barnaby already has his skates on.",
        "Gaston has new stock. No refunds, obviously.",
        "The yeti is waiting for his order. He won't say a word, but he's waiting.",
        "The ice floe is quiet today. For now.",
    };
    const int n = (int)(sizeof(FR) / sizeof(FR[0]));
    // Un rappel par jour à 11 h, à partir de demain (le joueur vient de jouer), pendant 7 jours.
    // shortcut: s'arrête après 7 jours sans ouvrir le jeu, pour ne pas harceler un joueur parti.
    std::time_t now = std::time(nullptr);
    for (int k = 1; k <= 7; k++) {
        std::tm tm = *std::localtime(&now);
        tm.tm_mday += k;
        tm.tm_hour = 11; tm.tm_min = 0; tm.tm_sec = 0; tm.tm_isdst = -1;
        long long at = (long long)std::mktime(&tm);
        int line = tm.tm_yday % n;
        platform::scheduleNotification(10 + k, at - (long long)now, "Hub Bear", L(FR[line], EN[line]));
    }
}

static void onFocus(bool focused)
{
    g_appFocused = focused;
    analytics::foreground(focused);
    if (g_app) {
        if (focused) platform::cancelNotifications();
        else scheduleReminders(*g_app);
    }
    if (!g_app || !g_app->assets.audioReady) return;
    if (!focused) {
        if (g_app->session) g_app->session->pause();
        save::write(g_app->save);
    }
    syncMusic(true);
}

// ---------------------------------------------------------------------------
// Autotest (PC uniquement) : parcourt les écrans, joue un service, capture.
// ---------------------------------------------------------------------------
#if !defined(PLATFORM_ANDROID)
struct SelfTest {
    bool        on = false;
    std::string dir;
    int         frame = 0;

    void shot(const char* name)
    {
        Image img = LoadImageFromScreen();
        // écran Windows à 200 % : le rendu occupe le coin bas-gauche du tampon
        int sw = GetScreenWidth(), sh = GetScreenHeight();
        if (img.width > sw) ImageCrop(&img, {0, (float)(img.height - sh), (float)sw, (float)sh});
        ExportImage(img, TextFormat("%s/%s.png", dir.c_str(), name));
        UnloadImage(img);
        TraceLog(LOG_WARNING, "SELFTEST: capture %s", name);
    }

    // Appelé avant le rendu de la frame.
    void before(App& app)
    {
        int f = frame;
        if (f == 1) { app.save = SaveData{}; app.save.applyDefaults(); app.save.coins = 1234; app.save.consentAsked = true; app.save.analytics = true; app.storyPage = 0; app.go(Screen::Story); }
        if (f == 4) app.save.consentAsked = false;   // capture de l'écran d'accord
        if (f == 8) app.save.consentAsked = true;
        if (f == 30) app.storyPage = 2;
        // Statistiques : le lot affiché en console doit rester du JSON valide (vérifié hors du jeu).
        if (f == 2) analytics::track("selftest_escape", {analytics::str("text", "guillemet\" antislash\\ ligne\n tab\t é")});
        if (f == 60) app.storyPage = 5;
        if (f == 90) app.go(Screen::Menu);
        if (f == 120) { app.go(Screen::Shop); app.shopTab = 2; }
        // Achat intégré (store simulé sur PC) : +250 pièces après passage par pollPurchases
        static int coinsBefore = 0;
        if (f == 124) { coinsBefore = app.save.coins; platform::iapBuy("coins_small"); }
        if (f == 127) TraceLog(LOG_WARNING, "SELFTEST: achat coins_small %s", app.save.coins == coinsBefore + 250 ? "OK" : "KO");
        if (f == 130) app.shopTab = 0;
        if (f == 150) {
            app.shopTab = 1; app.shopCat = 0;
            for (const char* id : {"skin_panda", "skin_marron", "hat_couronne", "bag_rouge", "skate_or", "trail_rainbow"}) app.save.owned.insert(id);
            app.save.equipped[COS_SKIN] = "skin_panda"; app.save.equipped[COS_HAT] = "hat_couronne";
            app.save.equipped[COS_BAG] = "bag_rouge"; app.save.equipped[COS_SKATE] = "skate_or";
            app.save.equipped[COS_TRAIL] = "trail_rainbow";
        }
        if (f == 157) app.shopCat = 1;
        if (f == 162) app.shopCat = 2;
        if (f == 174) app.shopCat = 3;
        if (f == 179) app.shopCat = 4;
        if (f == 420 && app.session) app.session->debugLookAt(0);
        if (f == 460 && app.session) app.session->debugLookAt(4);
        if (f == 500 && app.session) app.session->debugLookAt(5);
        if (f == 540 && app.session) app.session->debugLookAt(6);
        if (f == 580 && app.session) app.session->debugLookAt(7);
        if (f == 620 && app.session) app.session->debugLookAt(8);
        if (f == 660 && app.session) app.session->debugLookAt(-1);
        if (f == 180) { app.save.custCount[0] = 12; app.save.custCount[1] = 4; app.save.custCount[3] = 49; app.go(Screen::Customers); }
        if (f == 210) { app.save.chalProg[0] = 2; app.go(Screen::Challenges); }
        if (f == 240) app.go(Screen::Settings);
        if (f == 270) {
            app.save.upgrades[UP_GPS] = 3; app.save.upgrades[UP_BRAKES] = 1; app.save.upgrades[UP_BAG] = 2;
            app.save.tutorialDone = false;
            app.autopilot = true;
            app.startShift();
        }
        if (f == 3000 && app.session) app.session->debugNight(true);
        if (f == 3700 && app.session) app.session->debugBlizzard();
        if (f == 5200 && app.session) app.session->pause();
        if (f == 5230 && app.session) app.session->endShift();
        // Pub récompensée (simulée sur PC) : pièces créditées seulement à la fin de la pub.
        static int coinsAd = 0;
        if (f == 5262) { coinsAd = app.save.coins; app.beginAd(AdSlot::Gold); }
        if (f >= 5300 && app.adSlot == AdSlot::None) {
            TraceLog(LOG_WARNING, "SELFTEST: pub récompensée %s", app.save.coins == coinsAd + cfg::GOLD_AD_GRANT ? "OK" : "KO");
            app.quit = true;
        }
    }

    // Appelé juste avant EndDrawing().
    void after(App& app)
    {
        static const struct { int f; const char* n; } shots[] = {
            {6, "00_accord"}, {20, "01_histoire"}, {50, "02_histoire_commandes"}, {80, "03_histoire_clients"}, {110, "04_menu"}, {126, "05_offres"},
            {140, "05_boutique_equipement"}, {156, "06_pelages"}, {160, "06_chapeaux"}, {168, "06_sacs"}, {178, "06_rollers"}, {179, "06_trainees"},
            {200, "07_carnet_clients"},
            {440, "18_hub"}, {480, "19_pingouin"}, {520, "20_morse"}, {560, "21_renard"}, {600, "22_yeti"}, {640, "23_phoques"},
            {230, "08_defis"}, {260, "09_options"}, {300, "10_tutoriel"}, {1800, "11_service"},
            {2600, "12_service_bis"}, {3300, "13_nuit_aurore"}, {3900, "14_blizzard"}, {4300, "15_blizzard_fin"},
            {5215, "16_pause"}, {5260, "17_bilan"},
        };
        for (auto& s : shots) if (s.f == frame) shot(s.n);
        if (frame == 5250) {
            const ShiftResult& r = app.lastResult;
            TraceLog(LOG_WARNING, "SELFTEST: livraisons=%d echecs=%d pieces=%d serie=%d habitues=%d defis=%d blizzards=%d aurore=%d",
                     r.deliveries, r.failed, r.coins, r.bestStreak, r.regulars, r.challenges, r.blizzards, r.auroraDeliveries);
        }
        frame++;
    }
};
#endif

#if defined(PLATFORM_IOS)
extern "C" {
const char *IosResourcePath(void);
int ios_boot(int argc, char **argv);
void hubbear_ios_init(void);
int hubbear_ios_frame(void);
}
#endif

static bool locateAssets()
{
#if defined(PLATFORM_ANDROID)
    return true;
#elif defined(PLATFORM_IOS)
    const char *res = IosResourcePath();
    if (res && res[0]) ChangeDirectory(res);
    return FileExists("Body.png");
#else
    const char* base = GetApplicationDirectory();
    for (const char* rel : {"assets", "../assets", "../../assets", "../../../assets"}) {
        const char* dir = TextFormat("%s%s", base, rel);
        if (FileExists(TextFormat("%s/Body.png", dir))) { ChangeDirectory(dir); return true; }
    }
    return FileExists("Body.png");
#endif
}

struct Host {
    App app;
#if !defined(PLATFORM_ANDROID)
    SelfTest test;
#endif
};

static Host *g_host = nullptr;

static void bootGame(int argc, char **argv)
{
    g_host = new Host();
#if !defined(PLATFORM_ANDROID) && !defined(PLATFORM_IOS)
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--selftest") == 0 && i + 1 < argc) { g_host->test.on = true; g_host->test.dir = argv[++i]; }
    }
#else
    (void)argc; (void)argv;
#endif

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
#if defined(PLATFORM_ANDROID) || defined(PLATFORM_IOS)
    InitWindow(0, 0, "Hub Bear");
#else
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(450, 900, "Hub Bear");
#endif
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    SetRandomSeed((unsigned)time(nullptr));
    locateAssets();

    App &app = g_host->app;
    g_app = &app;
    platform::setFocusCallback(onFocus);
    save::load(app.save);
    setLang((Lang)app.save.lang);
    analytics::start(app.save);
    {
        const char* skus[16];
        int n = std::min(offers::storeCount(), 16);
        for (int i = 0; i < n; i++) skus[i] = offers::store(i).sku;
        platform::iapStart(skus, n);
    }
    if (app.save.consentAsked) platform::adsStart(cfg::ADMOB_INTERSTITIAL, cfg::ADMOB_REWARDED);   // sinon après l'écran d'accord
    challenges::refresh(app.save);
    app.assets.load();
    app.ui.attach(&app.assets, &app.input);
    app.applyAudio();
    platform::initAudioFocus();
    platform::cancelNotifications();      // le joueur est là : plus besoin des rappels
    // À chaque lancement : rien ne s'affiche si c'est déjà accordé ; iOS ne demande qu'une fois,
    // Android arrête de lui-même après deux refus.
    platform::requestNotifications();
    syncMusic(true);
    app.screen = app.save.storySeen ? Screen::Menu : Screen::Story;

#if !defined(PLATFORM_ANDROID) && !defined(PLATFORM_IOS)
    if (g_host->test.on) SetTargetFPS(0);
#endif
}

static void shutdownGame()
{
    if (!g_host) return;
    App &app = g_host->app;
    save::write(app.save);
    app.session.reset();
    analytics::foreground(false);   // fin de session + envoi
    app.assets.unload();
    platform::shutdown();
    g_app = nullptr;
    CloseWindow();
    delete g_host;
    g_host = nullptr;
}

static void frameGame()
{
    App &app = g_host->app;
    float dt = std::min(GetFrameTime(), 0.05f);
#if !defined(PLATFORM_ANDROID)
    if (g_host->test.on) { dt = 1.0f / 60.0f; g_host->test.before(app); }
#endif
    app.time += dt;
    app.screenTime += dt;
    app.input.update();
    if (app.adSlot != AdSlot::None) {
        app.adTime += dt;
        app.input.consumeAll();
        platform::AdEvent ev;
        while (app.adSlot != AdSlot::None && platform::adsPoll(ev)) {
            if (ev.kind == platform::AdEvent::Reward) app.adRewarded = true;
            else if (ev.kind == platform::AdEvent::Opened) app.adOpened = true;
            else app.finishAd(ev.kind == platform::AdEvent::Closed);
        }
        // Filet de sécurité : la pub ne s'est jamais ouverte. Android fige le jeu pendant la pub ;
        // iOS non, d'où adOpened pour ne pas couper une vidéo de 30 s.
        if (app.adSlot != AdSlot::None && !app.adOpened && app.adTime > 10.0f) app.finishAd(false);
    }
    pollPurchases(app);
    app.ui.beginFrame();
    g_musicPoll += dt;
    if (g_musicPoll >= 0.4f) { g_musicPoll = 0.0f; syncMusic(false); }
    if (app.assets.audioReady && g_musicOn) UpdateMusicStream(app.assets.music);

    if (app.screen == Screen::Game && app.session) app.session->update(dt);
    if (app.screen == Screen::Game && app.session && app.session->done()) app.finishShift();

    app.assets.syncLooks(app.save);
    BeginDrawing();
    if (app.screen == Screen::Game && app.session) {
        app.session->draw();
    } else {
        ClearBackground(pal::bg);
        app.ui.begin();
        if (!app.save.consentAsked) screenConsent(app);   // premier lancement : accord avant tout le reste
        else switch (app.screen) {
        case Screen::Story:      screenStory(app); break;
        case Screen::Menu:       screenMenu(app); break;
        case Screen::Shop:       screenShop(app); break;
        case Screen::Settings:   screenSettings(app); break;
        case Screen::Results:    screenResults(app); break;
        case Screen::Challenges: screenChallenges(app); break;
        case Screen::Customers:  screenCustomers(app); break;
        default:                 app.go(Screen::Menu); break;
        }
        drawNotify(app);
        app.ui.end();
    }
#if !defined(PLATFORM_ANDROID)
    if (g_host->test.on) g_host->test.after(app);
#endif
    if (app.adSlot != AdSlot::None) {
        app.ui.begin();
        drawAdOverlay(app);
        app.ui.end();
    }
    EndDrawing();
}

#if defined(PLATFORM_IOS)
extern "C" void hubbear_ios_init(void) { bootGame(0, nullptr); }
extern "C" int hubbear_ios_frame(void)
{
    if (!g_host) return 0;
    if (g_host->app.quit || WindowShouldClose()) { shutdownGame(); return 0; }
    frameGame();
    if (!g_host || g_host->app.quit || WindowShouldClose()) { shutdownGame(); return 0; }
    return 1;
}
#endif

int main(int argc, char **argv)
{
#if defined(PLATFORM_IOS)
    return ios_boot(argc, argv);
#else
    bootGame(argc, argv);
    while (g_host && !WindowShouldClose() && !g_host->app.quit) frameGame();
    shutdownGame();
    return 0;
#endif
}
