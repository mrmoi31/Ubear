package hubbear.ledopi.fr;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;

import com.google.android.gms.ads.AdError;
import com.google.android.gms.ads.AdRequest;
import com.google.android.gms.ads.AgeRestrictedTreatment;
import com.google.android.gms.ads.FullScreenContentCallback;
import com.google.android.gms.ads.LoadAdError;
import com.google.android.gms.ads.MobileAds;
import com.google.android.gms.ads.RequestConfiguration;
import com.google.android.gms.ads.interstitial.InterstitialAd;
import com.google.android.gms.ads.interstitial.InterstitialAdLoadCallback;
import com.google.android.gms.ads.rewarded.RewardedAd;
import com.google.android.gms.ads.rewarded.RewardedAdLoadCallback;
import com.google.android.ump.ConsentInformation;
import com.google.android.ump.ConsentRequestParameters;
import com.google.android.ump.UserMessagingPlatform;

import java.util.concurrent.ConcurrentLinkedQueue;

/**
 * Publicités AdMob pour le C++ (Platform.cpp).
 * 1. Consentement RGPD de Google (UMP) : formulaire affiché aux joueurs de l'UE,
 *    réglé dans la console AdMob (Confidentialité et messages).
 * 2. Préchargement d'une interstitielle et d'une récompensée, rechargées après chaque affichage.
 * Tout tourne sur le thread UI ; le jeu lit les résultats à chaque image avec poll() :
 * "reward" (regardée jusqu'au bout), "closed" (pub fermée), "failed" (aucune pub prête).
 */
public final class Ads {
    private static final ConcurrentLinkedQueue<String> events = new ConcurrentLinkedQueue<>();
    private static final Handler ui = new Handler(Looper.getMainLooper());
    private static final long RETRY_MS = 60_000;

    // Champs ci-dessous lus et écrits sur le thread UI uniquement (sauf activity, écrit une fois).
    private static volatile Activity activity;
    private static String interId, rewardId;
    private static boolean initialized, loadingInter, loadingReward;
    private static InterstitialAd inter;
    private static RewardedAd rewarded;

    private Ads() {}

    public static synchronized void start(Activity act, String interstitialId, String rewardedId) {
        if (activity != null) return;
        activity = act;
        interId = interstitialId;
        rewardId = rewardedId;
        ui.post(() -> {
            ConsentInformation ci = UserMessagingPlatform.getConsentInformation(act);
            ci.requestConsentInfoUpdate(act, new ConsentRequestParameters.Builder().setTagForUnderAgeOfConsent(true).build(),
                    () -> UserMessagingPlatform.loadAndShowConsentFormIfRequired(act, err -> init(ci)),
                    err -> init(ci));
            init(ci);   // consentement déjà donné à un lancement précédent : pas besoin d'attendre
        });
    }

    private static void init(ConsentInformation ci) {
        if (initialized || !ci.canRequestAds()) return;
        initialized = true;
        // Jeu tout public, âge non demandé : chaque joueur est traité comme un enfant
        // (pubs non personnalisées, classées G, sans identifiant publicitaire). À régler avant initialize().
        MobileAds.setRequestConfiguration(MobileAds.getRequestConfiguration().toBuilder()
                .setAgeRestrictedTreatment(AgeRestrictedTreatment.CHILD)
                .setMaxAdContentRating(RequestConfiguration.MAX_AD_CONTENT_RATING_G).build());
        // initialize() sur un autre thread : recommandé par Google pour éviter un blocage (ANR) au démarrage.
        new Thread(() -> MobileAds.initialize(activity, status -> ui.post(() -> {
            loadInter();
            loadReward();
        }))).start();
    }

    private static void loadInter() {
        if (inter != null || loadingInter) return;
        loadingInter = true;
        InterstitialAd.load(activity, interId, new AdRequest.Builder().build(), new InterstitialAdLoadCallback() {
            @Override public void onAdLoaded(InterstitialAd ad) { inter = ad; loadingInter = false; }
            @Override public void onAdFailedToLoad(LoadAdError e) { loadingInter = false; ui.postDelayed(Ads::loadInter, RETRY_MS); }
        });
    }

    private static void loadReward() {
        if (rewarded != null || loadingReward) return;
        loadingReward = true;
        RewardedAd.load(activity, rewardId, new AdRequest.Builder().build(), new RewardedAdLoadCallback() {
            @Override public void onAdLoaded(RewardedAd ad) { rewarded = ad; loadingReward = false; }
            @Override public void onAdFailedToLoad(LoadAdError e) { loadingReward = false; ui.postDelayed(Ads::loadReward, RETRY_MS); }
        });
    }

    /** reward = pub récompensée, sinon interstitielle. Pas de pub prête : "failed" tout de suite. */
    public static void show(boolean reward) {
        ui.post(() -> {
            Activity act = activity;
            if (act == null || (reward ? rewarded == null : inter == null)) {
                events.add("failed");
                if (initialized) { if (reward) loadReward(); else loadInter(); }
                return;
            }
            FullScreenContentCallback cb = new FullScreenContentCallback() {
                // Léger délai : la récompense peut être signalée juste après la fermeture.
                @Override public void onAdDismissedFullScreenContent() { ui.postDelayed(() -> events.add("closed"), 300); }
                @Override public void onAdFailedToShowFullScreenContent(AdError e) { events.add("failed"); }
            };
            if (reward) {
                RewardedAd ad = rewarded;
                rewarded = null;
                ad.setFullScreenContentCallback(cb);
                ad.show(act, item -> events.add("reward"));
                loadReward();
            } else {
                InterstitialAd ad = inter;
                inter = null;
                ad.setFullScreenContentCallback(cb);
                ad.show(act);
                loadInter();
            }
        });
    }

    public static String poll() {
        return events.poll();
    }

    /** RGPD : le joueur doit pouvoir revoir son choix ; vrai si Google l'exige (UE). */
    public static boolean privacyRequired() {
        Activity act = activity;
        return act != null && UserMessagingPlatform.getConsentInformation(act).getPrivacyOptionsRequirementStatus()
                == ConsentInformation.PrivacyOptionsRequirementStatus.REQUIRED;
    }

    public static void privacyForm() {
        Activity act = activity;
        if (act != null) ui.post(() -> UserMessagingPlatform.showPrivacyOptionsForm(act, err -> {}));
    }
}
