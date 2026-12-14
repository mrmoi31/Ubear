#include "World.hpp"
#include "../core/Config.hpp"

#include <raymath.h>
#include <algorithm>
#include <cmath>
#include <thread>

static float smooth01(float a, float b, float x)
{
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Mélange de couleurs inline (ColorLerp de raylib n'est pas inlinable : x6 par pixel sur 2,5 M pixels).
static inline Color mix(Color a, Color b, float t)
{
    return {(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
            (unsigned char)(a.b + (b.b - a.b) * t), 255};
}

// Bruit de valeur (décor uniquement) : grille 256x256 périodique tirée à chaque génération.
static float g_lattice[256 * 256];

static float hash01(int x, int y, unsigned seed)
{
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFFFu) / 16777215.0f;
}

static float vnoise(float x, float y)
{
    float xf = std::floor(x), yf = std::floor(y);
    int xi = (int)xf & 255, yi = (int)yf & 255, xj = (xi + 1) & 255, yj = (yi + 1) & 255;
    float fx = x - xf, fy = y - yf;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = g_lattice[yi * 256 + xi], b = g_lattice[yi * 256 + xj];
    float c = g_lattice[yj * 256 + xi], d = g_lattice[yj * 256 + xj];
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

void World::generate()
{
    const int N = cfg::MAP_IMAGE_SIZE;
    n_ = N;
    seed_ = (unsigned)GetRandomValue(1, 1 << 30);
    Image cell = GenImageCellular(N, N, cfg::CELL_SIZE);
    const Color* cp = (const Color*)cell.data;

    water_.assign((size_t)N * N, 0.0f);
    const float half = N * 0.5f;

    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            int i = y * N + x;
            float nb = cp[i].r / 255.0f;
            for (int k = 0; k < cfg::RIVER_POWER - 1; k++) nb *= nb;

            float d = std::hypot(x - half, y - half) / N / 2.0f;
            float isl;
            if (d < cfg::ISLAND_INNER) isl = 0.0f;
            else if (d > cfg::ISLAND_OUTER) isl = 1.0f;
            else isl = (d - cfg::ISLAND_INNER) / (cfg::ISLAND_OUTER - cfg::ISLAND_INNER);

            water_[i] = nb + (1.0f - nb) * isl;
        }
    }
    UnloadImage(cell);

    // Image d'affichage 2x plus fine que la grille d'eau : rivages plus nets.
    for (int i = 0; i < 256 * 256; i++) g_lattice[i] = hash01(i & 255, i >> 8, seed_);
    const int T = N * 2;
    const float unit = cfg::WORLD_SIZE / T;          // unités monde par pixel
    const float ISO = 0.3f;                          // seuil glace / eau (comme inWater)
    const float WALL = 7.0f;                         // hauteur de la falaise de glace (pixels)
    Image img = GenImageColor(T, T, WHITE);
    Color* out = (Color*)img.data;

    // Pixels indépendants : bandes de lignes réparties sur les cœurs (lecture seule de water_ et g_lattice).
    auto rows = [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < T; x++) {
            Vector2 p = {(x + 0.5f) * unit, (y + 0.5f) * unit};
            float w = waterAt(p);
            // distance signée au rivage en pixels (gradient local) : bords anti-crénelés
            float shore = w < ISO ? -99.0f : 99.0f;
            if (w > 0.08f && w < 0.6f) {
                float gx = waterAt({p.x + unit, p.y}) - waterAt({p.x - unit, p.y});
                float gy = waterAt({p.x, p.y + unit}) - waterAt({p.x, p.y - unit});
                shore = (w - ISO) / (std::sqrt(gx * gx + gy * gy) * 0.5f + 1e-5f);
            }
            float cover = std::clamp(shore + 0.5f, 0.0f, 1.0f);

            Color ice = WHITE, sea = WHITE;
            if (cover < 1.0f) {
                // neige : congères (creux bleutés), stries de vent, paillettes, liseré net au bord
                float drift = vnoise(p.x / 420.0f, p.y / 420.0f) * 0.7f + vnoise(p.x / 150.0f + 50.0f, p.y / 150.0f) * 0.3f;
                float ripple = vnoise((p.x * 0.9f + p.y * 0.43f) / 90.0f + 100.0f, (p.y * 0.9f - p.x * 0.43f) / 16.0f);
                ice = mix(Color{214, 229, 248, 255}, Color{248, 251, 255, 255}, smooth01(0.3f, 0.7f, drift));
                ice = mix(ice, Color{226, 237, 251, 255}, smooth01(0.5f, 0.85f, ripple) * 0.35f);
                if (drift > 0.45f && hash01(x, y, seed_ + 3) > 0.9985f) ice = WHITE;
                ice = mix(ice, WHITE, smooth01(-5.0f, -2.0f, shore) * 0.7f);
                ice = mix(ice, Color{132, 184, 226, 255}, smooth01(-1.8f, -0.3f, shore));
            }
            if (cover > 0.0f) {
                // mer : turquoise au bord, bleu profond au large, reflets lents, écume au rivage
                float deep = smooth01(0.3f, 0.85f, w);
                sea = mix(Color{70, 182, 226, 255}, Color{22, 72, 156, 255}, deep);
                sea = mix(sea, Color{40, 112, 196, 255}, vnoise(p.x / 300.0f + 150.0f, p.y / 300.0f) * 0.35f * deep);
                if (shore < 3.0f) {
                    float foam = (1.0f - smooth01(0.5f, 3.0f, shore)) * (0.55f + 0.45f * vnoise(p.x / 36.0f + 200.0f, p.y / 36.0f));
                    sea = mix(sea, Color{236, 248, 255, 255}, foam);
                }
                // falaise de glace (faux relief) sous les bords sud, écume à son pied
                if (w < 0.6f) {
                    float dist = w < ISO ? 0.0f : 99.0f, prev = w;
                    for (int k = 1; dist > 98.0f && k <= (int)WALL + 3; k++) {
                        float cur = waterAt({p.x, p.y - k * unit});
                        if (cur < ISO) dist = k - 1 + (prev - ISO) / std::max(prev - cur, 1e-5f);
                        prev = cur;
                    }
                    if (dist < WALL + 3.0f) {
                        // paroi claire en haut, plus sombre vers l'eau, ligne de flottaison puis écume
                        Color face = mix(Color{222, 242, 252, 255}, Color{124, 192, 230, 255}, smooth01(0.0f, WALL, dist));
                        face = mix(face, Color{58, 118, 178, 255}, smooth01(WALL - 1.5f, WALL - 0.3f, dist));
                        sea = mix(sea, Color{240, 250, 255, 255}, 0.85f * (1.0f - smooth01(WALL + 1.0f, WALL + 3.0f, dist)));
                        sea = mix(sea, face, 1.0f - smooth01(WALL - 0.3f, WALL + 0.5f, dist));
                    }
                }
            }
            out[y * T + x] = mix(ice, sea, cover);
        }
    }
    };
    int nt = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    std::vector<std::thread> pool;
    for (int k = 1; k < nt; k++) pool.emplace_back(rows, T * k / nt, T * (k + 1) / nt);
    rows(0, T / nt);
    for (auto& th : pool) th.join();

    tex_ = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(tex_, TEXTURE_FILTER_BILINEAR);
}

void World::unload()
{
    if (tex_.id) UnloadTexture(tex_);
    tex_ = Texture2D{};
}

void World::draw() const
{
    DrawTexturePro(tex_, {0, 0, (float)tex_.width, (float)tex_.height},
                   {0, 0, cfg::WORLD_SIZE, cfg::WORLD_SIZE}, {0, 0}, 0.0f, WHITE);
}

void World::drawWaves(Rectangle view, float time) const
{
    // Une vaguelette possible par case : position, rythme et taille tirés du hash de la case.
    const float C = 170.0f;
    int x0 = (int)std::floor(view.x / C) - 1, x1 = (int)std::floor((view.x + view.width) / C);
    int y0 = (int)std::floor(view.y / C) - 1, y1 = (int)std::floor((view.y + view.height) / C);
    for (int cy = y0; cy <= y1; cy++) {
        for (int cx = x0; cx <= x1; cx++) {
            float r1 = hash01(cx, cy, seed_ + 10), r2 = hash01(cx, cy, seed_ + 11), r3 = hash01(cx, cy, seed_ + 12);
            float a = std::sin(time * (0.6f + 0.6f * r3) + r1 * 2.0f * PI);
            if (a < 0.2f) continue;
            Vector2 p = {(cx + 0.15f + 0.7f * r1) * C + std::sin(time * 0.5f + r2 * 2.0f * PI) * 12.0f,
                         (cy + 0.15f + 0.7f * r2) * C};
            float w = waterAt(p);
            if (w < 0.4f) continue;
            float k = (a - 0.2f) / 0.8f * smooth01(0.4f, 0.55f, w);
            float rad = 20.0f + 16.0f * r3;
            Color col = Fade(Color{225, 242, 255, 255}, 0.4f * k);
            DrawRing(p, rad - 4.5f, rad, 215, 325, 10, col);
            DrawRing({p.x + rad * 1.3f, p.y + 7.0f}, rad * 0.7f - 3.5f, rad * 0.7f, 215, 325, 8, col);
        }
    }
}

float World::waterAt(Vector2 p) const
{
    if (n_ == 0) return 1.0f;
    float fx = p.x / cfg::MAP_SCALE - 0.5f, fy = p.y / cfg::MAP_SCALE - 0.5f;
    if (fx < 0 || fy < 0 || fx >= n_ - 1 || fy >= n_ - 1) return 1.0f;
    int x0 = (int)fx, y0 = (int)fy;
    float tx = fx - x0, ty = fy - y0;
    const float* r0 = &water_[(size_t)y0 * n_ + x0];
    const float* r1 = r0 + n_;
    float a = r0[0] + (r0[1] - r0[0]) * tx;
    float b = r1[0] + (r1[1] - r1[0]) * tx;
    return a + (b - a) * ty;
}

bool World::solidIce(Vector2 p, float margin) const
{
    if (waterAt(p) > 0.08f) return false;
    for (int k = 0; k < 8; k++) {
        float a = k * PI / 4.0f;
        if (waterAt({p.x + std::cos(a) * margin, p.y + std::sin(a) * margin}) > 0.2f) return false;
    }
    return true;
}

Vector2 World::center() const { return {cfg::WORLD_SIZE * 0.5f, cfg::WORLD_SIZE * 0.5f}; }

Vector2 World::randomIcePoint(Vector2 from, float minD, float maxD) const
{
    for (int tries = 0; tries < 400; tries++) {
        float a = GetRandomValue(0, 3600) / 3600.0f * 2.0f * PI;
        float d = minD + (maxD - minD) * (GetRandomValue(0, 1000) / 1000.0f);
        Vector2 p = {from.x + std::cos(a) * d, from.y + std::sin(a) * d};
        if (solidIce(p)) return p;
    }
    for (int tries = 0; tries < 2000; tries++) {
        Vector2 p = {(float)GetRandomValue(800, (int)cfg::WORLD_SIZE - 800), (float)GetRandomValue(800, (int)cfg::WORLD_SIZE - 800)};
        if (solidIce(p)) return p;
    }
    return center();
}
