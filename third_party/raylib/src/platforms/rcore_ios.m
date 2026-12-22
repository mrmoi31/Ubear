// Backend iOS de raylib : UIKit + OpenGL ES 2.
// Inclus depuis rcore.c quand PLATFORM_IOS est défini.
// La boucle de jeu est hubbear_ios_frame, appelée par le CADisplayLink.

#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <OpenGLES/ES2/gl.h>
#import <OpenGLES/ES2/glext.h>
#import <QuartzCore/CAEAGLLayer.h>
#import <UserNotifications/UserNotifications.h>
#import <StoreKit/StoreKit.h>
#import <GoogleMobileAds/GoogleMobileAds.h>
#import <UserMessagingPlatform/UserMessagingPlatform.h>
#import <dlfcn.h>

extern void hubbear_ios_init(void);
extern int hubbear_ios_frame(void);
extern void HubBearOnFocusChange(int focused);

static EAGLContext *g_ctx = nil;
static UIWindow *g_window = nil;
static UIView *g_view = nil;
static CADisplayLink *g_link = nil;
static GLuint g_fbo = 0, g_color = 0, g_depth = 0;
static char g_docs[1024] = { 0 };
static char g_res[1024] = { 0 };

#define IOS_MAX_TOUCHES 8
static float g_tx[IOS_MAX_TOUCHES];
static float g_ty[IOS_MAX_TOUCHES];
static int g_tid[IOS_MAX_TOUCHES];
static int g_touchCount = 0;

unsigned int iosDefaultFramebuffer(void) { return g_fbo; }
const char *IosDocumentsPath(void) { return g_docs; }
const char *IosResourcePath(void) { return g_res; }

static void *IosGlLoader(const char *name)
{
    return dlsym(RTLD_DEFAULT, name);
}

static void IosCopyPath(char *dst, int cap, NSString *src, bool slash)
{
    if (src == nil) { dst[0] = '\0'; return; }
    NSString *s = slash ? [src stringByAppendingString:@"/"] : src;
    strncpy(dst, s.UTF8String, (size_t)cap - 1);
    dst[cap - 1] = '\0';
}

static void IosSyncTouches(NSSet *touches, UIView *view)
{
    g_touchCount = 0;
    float scale = (float)view.contentScaleFactor;
    for (UITouch *t in touches) {
        if (t.phase == UITouchPhaseEnded || t.phase == UITouchPhaseCancelled) continue;
        if (g_touchCount >= IOS_MAX_TOUCHES) break;
        CGPoint p = [t locationInView:view];
        g_tx[g_touchCount] = (float)p.x * scale;
        g_ty[g_touchCount] = (float)p.y * scale;
        g_tid[g_touchCount] = (int)((intptr_t)t & 0x7fffffff);
        g_touchCount++;
    }
}

@interface HubBearGLView : UIView
@end

@implementation HubBearGLView
+ (Class)layerClass { return [CAEAGLLayer class]; }
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { (void)touches; IosSyncTouches(event.allTouches, self); }
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { (void)touches; IosSyncTouches(event.allTouches, self); }
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { (void)touches; IosSyncTouches(event.allTouches, self); }
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { (void)touches; IosSyncTouches(event.allTouches, self); }
@end

@interface HubBearViewController : UIViewController
@end

@implementation HubBearViewController
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }
@end

@interface HubBearAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation HubBearAppDelegate
- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)launchOptions
{
    (void)application; (void)launchOptions;
    [[AVAudioSession sharedInstance] setCategory:AVAudioSessionCategoryAmbient error:nil];
    [[AVAudioSession sharedInstance] setActive:YES error:nil];
    IosCopyPath(g_res, (int)sizeof(g_res), [NSBundle mainBundle].resourcePath, true);
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    IosCopyPath(g_docs, (int)sizeof(g_docs), docs, true);

    CGRect frame = [UIScreen mainScreen].bounds;
    g_window = [[UIWindow alloc] initWithFrame:frame];
    HubBearViewController *vc = [[HubBearViewController alloc] init];
    g_view = [[HubBearGLView alloc] initWithFrame:frame];
    g_view.contentScaleFactor = [UIScreen mainScreen].scale;
    g_view.multipleTouchEnabled = YES;
    CAEAGLLayer *layer = (CAEAGLLayer *)g_view.layer;
    layer.opaque = YES;
    layer.contentsScale = g_view.contentScaleFactor;
    layer.drawableProperties = @{
        kEAGLDrawablePropertyRetainedBacking : @NO,
        kEAGLDrawablePropertyColorFormat : kEAGLColorFormatRGBA8
    };
    vc.view = g_view;
    g_window.rootViewController = vc;
    [g_window makeKeyAndVisible];

    hubbear_ios_init();

    g_link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
    [g_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
    return YES;
}

- (void)tick:(CADisplayLink *)link
{
    (void)link;
    if (!hubbear_ios_frame()) {
        [g_link invalidate];
        g_link = nil;
    }
}

- (void)applicationWillResignActive:(UIApplication *)application
{
    (void)application;
    HubBearOnFocusChange(0);
}

- (void)applicationDidBecomeActive:(UIApplication *)application
{
    (void)application;
    HubBearOnFocusChange(1);
}
@end

// Retour haptique : kSystemSoundID_Vibrate dure ~400 ms quelle que soit la demande,
// donc une poussée de patte faisait vibrer en continu. Durée demandée -> force du tap.
void IosHaptic(int ms)
{
    static UIImpactFeedbackGenerator *gen[3];
    int i = ms < 30 ? 0 : (ms < 100 ? 1 : 2);
    if (gen[i] == nil) {
        const UIImpactFeedbackStyle style[3] = {
            UIImpactFeedbackStyleLight, UIImpactFeedbackStyleMedium, UIImpactFeedbackStyleHeavy
        };
        gen[i] = [[UIImpactFeedbackGenerator alloc] initWithStyle:style[i]];
    }
    [gen[i] impactOccurred];
    [gen[i] prepare];
}

// Notifications locales (énergie pleine, rappel quotidien), appelées par Platform.cpp.
void IosNotifyRequest(void)
{
    UNAuthorizationOptions opts = UNAuthorizationOptionAlert | UNAuthorizationOptionSound | UNAuthorizationOptionBadge;
    [[UNUserNotificationCenter currentNotificationCenter] requestAuthorizationWithOptions:opts
        completionHandler:^(BOOL granted, NSError *error) { (void)granted; (void)error; }];
}

void IosNotifySchedule(int nid, long long delaySec, const char *title, const char *text)
{
    UNMutableNotificationContent *c = [[UNMutableNotificationContent alloc] init];
    c.title = [NSString stringWithUTF8String:title];
    c.body = [NSString stringWithUTF8String:text];
    c.sound = [UNNotificationSound defaultSound];
    UNTimeIntervalNotificationTrigger *t =
        [UNTimeIntervalNotificationTrigger triggerWithTimeInterval:(NSTimeInterval)(delaySec > 1 ? delaySec : 1) repeats:NO];
    NSString *ident = [NSString stringWithFormat:@"hubbear.%d", nid];
    UNNotificationRequest *req = [UNNotificationRequest requestWithIdentifier:ident content:c trigger:t];
    [[UNUserNotificationCenter currentNotificationCenter] addNotificationRequest:req withCompletionHandler:nil];
}

void IosNotifyCancelAll(void)
{
    UNUserNotificationCenter *center = [UNUserNotificationCenter currentNotificationCenter];
    [center removeAllPendingNotificationRequests];
    [center removeAllDeliveredNotifications];
}

// Statistiques : lot écrit dans Application Support/telemetry puis posté sur une file série.
// Un lot n'est supprimé qu'une fois accepté (ou refusé en 4xx) ; sans réseau il repart au prochain envoi.
void IosTelemetrySend(const char *url, const char *body)
{
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    static unsigned seq = 0;
    dispatch_once(&once, ^{ queue = dispatch_queue_create("com.hubbear.telemetry", DISPATCH_QUEUE_SERIAL); });

    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *base = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    NSString *dir = [base stringByAppendingPathComponent:@"telemetry"];
    [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    long long ms = (long long)([[NSDate date] timeIntervalSince1970] * 1000.0);
    NSString *name = [NSString stringWithFormat:@"%013lld_%04u.json", ms, seq++ % 10000];
    NSData *data = [NSData dataWithBytes:body length:strlen(body)];
    if (![data writeToFile:[dir stringByAppendingPathComponent:name] atomically:YES]) return;
    NSURL *target = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
    if (target == nil) return;

    dispatch_async(queue, ^{
        NSArray *files = [[fm contentsOfDirectoryAtPath:dir error:nil] sortedArrayUsingSelector:@selector(compare:)];
        NSInteger drop = (NSInteger)files.count - 200;   // hors ligne longtemps : on garde les 200 plus récents
        for (NSString *f in files) {
            NSString *path = [dir stringByAppendingPathComponent:f];
            if (drop-- > 0) { [fm removeItemAtPath:path error:nil]; continue; }
            NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:target];
            req.HTTPMethod = @"POST";
            req.timeoutInterval = 10;
            [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
            req.HTTPBody = [NSData dataWithContentsOfFile:path];
            __block NSInteger code = -1;
            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            [[[NSURLSession sharedSession] dataTaskWithRequest:req completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) {
                (void)d;
                if (e == nil && [r isKindOfClass:[NSHTTPURLResponse class]]) code = ((NSHTTPURLResponse *)r).statusCode;
                dispatch_semaphore_signal(done);
            }] resume];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            if (code >= 200 && code < 500) [fm removeItemAtPath:path error:nil];
            else break;
        }
    });
}

// ---------------------------------------------------------------------------
// Achats intégrés (StoreKit 1 : StoreKit 2 n'existe qu'en Swift).
// Les réponses sont mises en file, lues par le jeu à chaque image (IosIapPoll).
// Types d'événements = ordre de platform::IapEvent::Kind : 0 prix, 1 acheté, 2 en attente, 3 échec.
// ---------------------------------------------------------------------------
@interface HubBearStore : NSObject <SKProductsRequestDelegate, SKPaymentTransactionObserver>
@property (nonatomic, strong) NSMutableArray<NSArray *> *events;                         // @[kind, sku, data]
@property (nonatomic, strong) NSMutableDictionary<NSString *, SKProduct *> *products;
@property (nonatomic, strong) NSMutableDictionary<NSString *, SKPaymentTransaction *> *unfinished;
@property (nonatomic, strong) SKProductsRequest *request;
@property (nonatomic, strong) NSSet<NSString *> *ids;
@end

@implementation HubBearStore
- (void)push:(int)kind sku:(NSString *)sku data:(NSString *)data
{
    @synchronized (self) { [self.events addObject:@[@(kind), sku ?: @"", data ?: @""]]; }
}
- (void)query
{
    self.request = [[SKProductsRequest alloc] initWithProductIdentifiers:self.ids];
    self.request.delegate = self;
    [self.request start];
}
- (void)productsRequest:(SKProductsRequest *)request didReceiveResponse:(SKProductsResponse *)response
{
    for (SKProduct *p in response.products) {
        NSNumberFormatter *f = [[NSNumberFormatter alloc] init];
        f.numberStyle = NSNumberFormatterCurrencyStyle;
        f.locale = p.priceLocale;
        @synchronized (self) { self.products[p.productIdentifier] = p; }
        [self push:0 sku:p.productIdentifier data:[f stringFromNumber:p.price]];
    }
}
- (void)paymentQueue:(SKPaymentQueue *)queue updatedTransactions:(NSArray<SKPaymentTransaction *> *)transactions
{
    for (SKPaymentTransaction *t in transactions) {
        NSString *sku = t.payment.productIdentifier;
        switch (t.transactionState) {
        case SKPaymentTransactionStatePurchased:
        case SKPaymentTransactionStateRestored:
            @synchronized (self) { self.unfinished[t.transactionIdentifier] = t; }
            [self push:1 sku:sku data:t.transactionIdentifier];   // finishTransaction après crédit (IosIapFinish)
            break;
        case SKPaymentTransactionStateDeferred:                   // contrôle parental : validation plus tard
            [self push:2 sku:sku data:@""];
            break;
        case SKPaymentTransactionStateFailed:
            [self push:3 sku:sku data:(t.error.code == SKErrorPaymentCancelled ? @"cancel" : [NSString stringWithFormat:@"%ld", (long)t.error.code])];
            [queue finishTransaction:t];
            break;
        default:
            break;
        }
    }
}
@end

static HubBearStore *hubbearStore = nil;

void IosIapStart(const char *const *skus, int count)
{
    if (hubbearStore != nil) return;
    hubbearStore = [[HubBearStore alloc] init];
    hubbearStore.events = [NSMutableArray array];
    hubbearStore.products = [NSMutableDictionary dictionary];
    hubbearStore.unfinished = [NSMutableDictionary dictionary];
    NSMutableSet *ids = [NSMutableSet set];
    for (int i = 0; i < count; i++) [ids addObject:[NSString stringWithUTF8String:skus[i]]];
    hubbearStore.ids = ids;
    // Dès le lancement : StoreKit redonne les achats payés mais pas encore terminés.
    [[SKPaymentQueue defaultQueue] addTransactionObserver:hubbearStore];
    [hubbearStore query];
}

void IosIapBuy(const char *sku)
{
    if (hubbearStore == nil) return;
    NSString *s = [NSString stringWithUTF8String:sku];
    SKProduct *p;
    @synchronized (hubbearStore) { p = hubbearStore.products[s]; }
    if (p == nil || ![SKPaymentQueue canMakePayments]) {
        [hubbearStore push:3 sku:s data:@"unavailable"];   // hors ligne, achats bloqués ou produit inconnu
        if (p == nil) [hubbearStore query];
        return;
    }
    [[SKPaymentQueue defaultQueue] addPayment:[SKPayment paymentWithProduct:p]];
}

int IosIapPoll(int *kind, char *sku, int skuLen, char *data, int dataLen)
{
    if (hubbearStore == nil) return 0;
    NSArray *e = nil;
    @synchronized (hubbearStore) {
        if (hubbearStore.events.count == 0) return 0;
        e = hubbearStore.events.firstObject;
        [hubbearStore.events removeObjectAtIndex:0];
    }
    *kind = [e[0] intValue];
    strlcpy(sku, [e[1] UTF8String], (size_t)skuLen);
    strlcpy(data, [e[2] UTF8String], (size_t)dataLen);
    return 1;
}

void IosIapFinish(const char *token)
{
    if (hubbearStore == nil) return;
    NSString *k = [NSString stringWithUTF8String:token];
    SKPaymentTransaction *t;
    @synchronized (hubbearStore) { t = hubbearStore.unfinished[k]; [hubbearStore.unfinished removeObjectForKey:k]; }
    if (t != nil) [[SKPaymentQueue defaultQueue] finishTransaction:t];
}

void IosIapRestore(void)
{
    if (hubbearStore != nil) [[SKPaymentQueue defaultQueue] restoreCompletedTransactions];
}

// ---------------------------------------------------------------------------
// Publicités AdMob, même logique que Ads.java :
// 1. consentement RGPD de Google (UMP), réglé dans la console AdMob ;
// 2. préchargement d'une interstitielle et d'une récompensée, rechargées après chaque affichage.
// Tout tourne sur le thread principal, comme la boucle de jeu (CADisplayLink).
// Événements lus par IosAdsPoll = ordre de platform::AdEvent::Kind :
// 0 récompense, 1 fermée, 2 échec (aucune pub prête), 3 ouverte.
// ---------------------------------------------------------------------------
@interface HubBearAds : NSObject <GADFullScreenContentDelegate>
@property (nonatomic, strong) NSMutableArray<NSNumber *> *events;
@property (nonatomic, copy) NSString *interId;
@property (nonatomic, copy) NSString *rewardId;
@property (nonatomic, strong) GADInterstitialAd *inter;
@property (nonatomic, strong) GADRewardedAd *rewarded;
@property (nonatomic, strong) id showing;   // pub à l'écran, gardée en vie jusqu'à sa fermeture
@property (nonatomic) BOOL initialized, loadingInter, loadingReward;
@end

@implementation HubBearAds
- (void)push:(int)kind
{
    @synchronized (self) { [self.events addObject:@(kind)]; }
}
- (void)initIfAllowed
{
    if (self.initialized || !UMPConsentInformation.sharedInstance.canRequestAds) return;
    self.initialized = YES;
    // Jeu tout public, âge non demandé : chaque joueur est traité comme un enfant
    // (pubs non personnalisées, classées G, sans identifiant publicitaire). À régler avant le démarrage du SDK.
    GADMobileAds.sharedInstance.requestConfiguration.ageRestrictedTreatment = GADAgeRestrictedTreatmentChild;
    GADMobileAds.sharedInstance.requestConfiguration.maxAdContentRating = GADMaxAdContentRatingGeneral;
    [GADMobileAds.sharedInstance startWithCompletionHandler:^(GADInitializationStatus *status) {
        (void)status;
        dispatch_async(dispatch_get_main_queue(), ^{ [self loadInter]; [self loadReward]; });
    }];
}
- (void)loadInter
{
    if (self.inter != nil || self.loadingInter) return;
    self.loadingInter = YES;
    [GADInterstitialAd loadWithAdUnitID:self.interId request:[GADRequest request]
                      completionHandler:^(GADInterstitialAd *ad, NSError *error) {
        (void)error;
        self.loadingInter = NO;
        self.inter = ad;
        if (ad == nil)   // pas de réseau ou pas de pub : nouvel essai dans 60 s
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(60 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self loadInter]; });
    }];
}
- (void)loadReward
{
    if (self.rewarded != nil || self.loadingReward) return;
    self.loadingReward = YES;
    [GADRewardedAd loadWithAdUnitID:self.rewardId request:[GADRequest request]
                  completionHandler:^(GADRewardedAd *ad, NSError *error) {
        (void)error;
        self.loadingReward = NO;
        self.rewarded = ad;
        if (ad == nil)
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(60 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self loadReward]; });
    }];
}
- (void)show:(BOOL)reward
{
    UIViewController *root = g_window.rootViewController;
    if (reward && self.rewarded != nil) {
        GADRewardedAd *ad = self.rewarded;
        self.rewarded = nil;
        self.showing = ad;
        ad.fullScreenContentDelegate = self;
        [ad presentFromRootViewController:root userDidEarnRewardHandler:^{ [self push:0]; }];
        [self loadReward];
    } else if (!reward && self.inter != nil) {
        GADInterstitialAd *ad = self.inter;
        self.inter = nil;
        self.showing = ad;
        ad.fullScreenContentDelegate = self;
        [ad presentFromRootViewController:root];
        [self loadInter];
    } else {
        [self push:2];
        if (self.initialized) { if (reward) [self loadReward]; else [self loadInter]; }
    }
}
- (void)adWillPresentFullScreenContent:(id<GADFullScreenPresentingAd>)ad
{
    (void)ad;
    [self push:3];
}
- (void)ad:(id<GADFullScreenPresentingAd>)ad didFailToPresentFullScreenContentWithError:(NSError *)error
{
    (void)ad; (void)error;
    self.showing = nil;
    [self push:2];
}
- (void)adDidDismissFullScreenContent:(id<GADFullScreenPresentingAd>)ad
{
    (void)ad;
    self.showing = nil;
    // Léger délai : la récompense peut être signalée juste après la fermeture.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.3 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self push:1]; });
}
@end

static HubBearAds *hubbearAds = nil;

void IosAdsStart(const char *interstitialId, const char *rewardedId)
{
    if (hubbearAds != nil) return;
    hubbearAds = [[HubBearAds alloc] init];
    hubbearAds.events = [NSMutableArray array];
    hubbearAds.interId = [NSString stringWithUTF8String:interstitialId];
    hubbearAds.rewardId = [NSString stringWithUTF8String:rewardedId];
    UMPRequestParameters *params = [[UMPRequestParameters alloc] init];
    params.tagForUnderAgeOfConsent = YES;
    [UMPConsentInformation.sharedInstance requestConsentInfoUpdateWithParameters:params
        completionHandler:^(NSError *error) {
            if (error != nil) { [hubbearAds initIfAllowed]; return; }
            [UMPConsentForm loadAndPresentIfRequiredFromViewController:g_window.rootViewController
                completionHandler:^(NSError *formError) { (void)formError; [hubbearAds initIfAllowed]; }];
        }];
    [hubbearAds initIfAllowed];   // consentement déjà donné à un lancement précédent : pas besoin d'attendre
}

void IosAdsShow(int rewarded)
{
    if (hubbearAds != nil) [hubbearAds show:rewarded != 0];
}

int IosAdsPoll(void)
{
    if (hubbearAds == nil) return -1;
    NSNumber *e;
    @synchronized (hubbearAds) {
        if (hubbearAds.events.count == 0) return -1;
        e = hubbearAds.events.firstObject;
        [hubbearAds.events removeObjectAtIndex:0];
    }
    return e.intValue;
}

// RGPD : le joueur doit pouvoir revoir son choix ; vrai si Google l'exige (UE).
int IosAdsPrivacyRequired(void)
{
    return hubbearAds != nil && UMPConsentInformation.sharedInstance.privacyOptionsRequirementStatus
        == UMPPrivacyOptionsRequirementStatusRequired;
}

void IosAdsPrivacyForm(void)
{
    [UMPConsentForm presentPrivacyOptionsFormFromViewController:g_window.rootViewController
        completionHandler:^(NSError *error) { (void)error; [hubbearAds initIfAllowed]; }];
}

int IosOtherMusicPlaying(void)
{
    AVAudioSession *session = [AVAudioSession sharedInstance];
    return (session.otherAudioPlaying || session.secondaryAudioShouldBeSilencedHint) ? 1 : 0;
}

int ios_boot(int argc, char **argv)
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, @"HubBearAppDelegate");
    }
}

static int IosBuildFramebuffer(void)
{
    CAEAGLLayer *layer = (CAEAGLLayer *)g_view.layer;
    glGenFramebuffers(1, &g_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glGenRenderbuffers(1, &g_color);
    glBindRenderbuffer(GL_RENDERBUFFER, g_color);
    if (![g_ctx renderbufferStorage:GL_RENDERBUFFER fromDrawable:layer]) {
        TRACELOG(LOG_WARNING, "IOS: renderbufferStorage failed");
        return -1;
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_color);

    GLint w = 0, h = 0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &w);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &h);

    glGenRenderbuffers(1, &g_depth);
    glBindRenderbuffer(GL_RENDERBUFFER, g_depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_depth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        TRACELOG(LOG_WARNING, "IOS: framebuffer incomplete");
        return -1;
    }

    CORE.Window.display.width = (int)w;
    CORE.Window.display.height = (int)h;
    CORE.Window.screen.width = (int)w;
    CORE.Window.screen.height = (int)h;
    CORE.Window.render.width = (int)w;
    CORE.Window.render.height = (int)h;
    CORE.Window.currentFbo.width = (int)w;
    CORE.Window.currentFbo.height = (int)h;
    glViewport(0, 0, w, h);
    TRACELOG(LOG_INFO, "IOS: framebuffer %d x %d", (int)w, (int)h);
    return 0;
}

bool WindowShouldClose(void) { return CORE.Window.shouldClose; }
void ToggleFullscreen(void) {}
void ToggleBorderlessWindowed(void) {}
void MaximizeWindow(void) {}
void MinimizeWindow(void) {}
void RestoreWindow(void) {}
void SetWindowState(unsigned int flags) { (void)flags; }
void ClearWindowState(unsigned int flags) { (void)flags; }
void SetWindowIcon(Image image) { (void)image; }
void SetWindowIcons(Image *images, int count) { (void)images; (void)count; }
void SetWindowTitle(const char *title) { (void)title; }
void SetWindowPosition(int x, int y) { (void)x; (void)y; }
void SetWindowMonitor(int monitor) { (void)monitor; }
void SetWindowMinSize(int width, int height) { (void)width; (void)height; }
void SetWindowMaxSize(int width, int height) { (void)width; (void)height; }
void SetWindowSize(int width, int height) { (void)width; (void)height; }
void SetWindowOpacity(float opacity) { (void)opacity; }
void SetWindowFocused(void) {}
void *GetWindowHandle(void) { return (__bridge void *)g_view; }
Vector2 GetWindowPosition(void) { return (Vector2){ 0.0f, 0.0f }; }
// Écran, framebuffer et touches sont déjà en pixels (IosBuildFramebuffer, IosSyncTouches).
// rcore.c multiplie par ce facteur sur __APPLE__ (viewport, scissor...) : il doit rester 1,
// sinon le rendu est agrandi x2/x3 et seul le coin haut-gauche est visible.
Vector2 GetWindowScaleDPI(void) { return (Vector2){ 1.0f, 1.0f }; }
int GetMonitorCount(void) { return 1; }
int GetCurrentMonitor(void) { return 0; }
Vector2 GetMonitorPosition(int monitor) { (void)monitor; return (Vector2){ 0.0f, 0.0f }; }
int GetMonitorWidth(int monitor) { (void)monitor; return CORE.Window.screen.width; }
int GetMonitorHeight(int monitor) { (void)monitor; return CORE.Window.screen.height; }
int GetMonitorPhysicalWidth(int monitor) { (void)monitor; return CORE.Window.screen.width; }
int GetMonitorPhysicalHeight(int monitor) { (void)monitor; return CORE.Window.screen.height; }
int GetMonitorRefreshRate(int monitor) { (void)monitor; return 60; }
const char *GetMonitorName(int monitor) { (void)monitor; return "iPhone"; }
void SetClipboardText(const char *text) { (void)text; }
const char *GetClipboardText(void) { return ""; }
void ShowCursor(void) {}
void HideCursor(void) {}
void EnableCursor(void) {}
void DisableCursor(void) {}

void SwapScreenBuffer(void)
{
    glBindRenderbuffer(GL_RENDERBUFFER, g_color);
    [g_ctx presentRenderbuffer:GL_RENDERBUFFER];
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
}

double GetTime(void)
{
    struct timespec ts = { 0 };
    clock_gettime(CLOCK_MONOTONIC, &ts);
    unsigned long long nano = (unsigned long long)ts.tv_sec * 1000000000LLU + (unsigned long long)ts.tv_nsec;
    if (CORE.Time.base == 0) CORE.Time.base = nano;
    return (double)(nano - CORE.Time.base) * 1e-9;
}

void OpenURL(const char *url)
{
    if (url == NULL) return;
    NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
    if (u != nil) [[UIApplication sharedApplication] openURL:u options:@{} completionHandler:nil];
}

int SetGamepadMappings(const char *mappings) { (void)mappings; return 0; }
void SetGamepadVibration(int gamepad, float leftMotor, float rightMotor, float duration)
{
    (void)gamepad; (void)leftMotor; (void)rightMotor; (void)duration;
}
void SetMousePosition(int x, int y)
{
    CORE.Input.Mouse.currentPosition = (Vector2){ (float)x, (float)y };
    CORE.Input.Mouse.previousPosition = CORE.Input.Mouse.currentPosition;
}
void SetMouseCursor(int cursor) { (void)cursor; }
const char *GetKeyName(int key) { (void)key; return ""; }

void PollInputEvents(void)
{
#if defined(SUPPORT_GESTURES_SYSTEM)
    UpdateGestures();
#endif
    CORE.Input.Keyboard.keyPressedQueueCount = 0;
    CORE.Input.Keyboard.charPressedQueueCount = 0;
    for (int i = 0; i < MAX_KEYBOARD_KEYS; i++) {
        CORE.Input.Keyboard.previousKeyState[i] = CORE.Input.Keyboard.currentKeyState[i];
        CORE.Input.Keyboard.keyRepeatInFrame[i] = 0;
    }
    for (int i = 0; i < MAX_TOUCH_POINTS; i++)
        CORE.Input.Touch.previousTouchState[i] = CORE.Input.Touch.currentTouchState[i];

    int n = g_touchCount;
    if (n > MAX_TOUCH_POINTS) n = MAX_TOUCH_POINTS;
    CORE.Input.Touch.pointCount = n;
    for (int i = 0; i < n; i++) {
        CORE.Input.Touch.pointId[i] = g_tid[i];
        CORE.Input.Touch.position[i] = (Vector2){ g_tx[i], g_ty[i] };
        CORE.Input.Touch.currentTouchState[i] = 1;
    }
    for (int i = n; i < MAX_TOUCH_POINTS; i++) CORE.Input.Touch.currentTouchState[i] = 0;

    if (n > 0) {
        CORE.Input.Touch.currentTouchState[MOUSE_BUTTON_LEFT] = 1;
        CORE.Input.Mouse.previousPosition = CORE.Input.Mouse.currentPosition;
        CORE.Input.Mouse.currentPosition = CORE.Input.Touch.position[0];
    } else {
        CORE.Input.Touch.currentTouchState[MOUSE_BUTTON_LEFT] = 0;
    }
    CORE.Input.Mouse.currentWheelMove = (Vector2){ 0.0f, 0.0f };
}

int InitPlatform(void)
{
    if (g_view == nil) {
        TRACELOG(LOG_WARNING, "IOS: GL view missing");
        return -1;
    }
    g_ctx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
    if (g_ctx == nil || ![EAGLContext setCurrentContext:g_ctx]) {
        TRACELOG(LOG_WARNING, "IOS: EAGLContext failed");
        return -1;
    }
    rlLoadExtensions(IosGlLoader);
    if (IosBuildFramebuffer() != 0) return -1;

    CORE.Window.fullscreen = true;
    CORE.Window.flags |= FLAG_FULLSCREEN_MODE;
    CORE.Window.flags &= ~FLAG_WINDOW_HIDDEN;
    CORE.Window.flags &= ~FLAG_WINDOW_MINIMIZED;
    CORE.Window.flags &= ~FLAG_WINDOW_UNFOCUSED;
    CORE.Window.ready = true;
    CORE.Storage.basePath = g_docs;
    InitTimer();
    TRACELOG(LOG_INFO, "PLATFORM: IOS: Initialized successfully");
    return 0;
}

void ClosePlatform(void)
{
    if (g_ctx != nil) {
        [EAGLContext setCurrentContext:g_ctx];
        if (g_fbo) glDeleteFramebuffers(1, &g_fbo);
        if (g_color) glDeleteRenderbuffers(1, &g_color);
        if (g_depth) glDeleteRenderbuffers(1, &g_depth);
        g_fbo = g_color = g_depth = 0;
        [EAGLContext setCurrentContext:nil];
        g_ctx = nil;
    }
}
