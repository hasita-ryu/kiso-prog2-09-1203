// 草地・土・雪を巡るスライム
// gcc kadai.c -o kadai && ./kadai
// 曲：「草地のさんぽ」（オリジナル）
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../mml/mml_lib.h"

enum { SIZE = 16, WIDTH = 38, HEIGHT = 20, GROUND_Y = 16,
       SLIME_X = 11, ZONE = 20, WORLD = 4 * ZONE, RESET_X = 56,
       PAUSE_FRAMES = 12, FRAME_MS = 90 };
enum Terrain { GRASS, SOIL, SNOW, STONE };
enum Coat { FLOWERS, EARTH, ICE, BARE };

static const char theme[] =
    "T106 @4 V4 Q5 O4 L8 "
    "C E G4 E D C4 "
    "D F A4 G F E4 "
    "E G > C4 < G A G4 "
    "F E D4 C4 R4";

static void show_usage(FILE *stream, const char *command)
{
    fprintf(stream, "使い方: %s [--once] [--mute]\n", command);
}

// 行ごとに16マス。ピリオドは背景が透けるマス。
static const char sprites[4][SIZE][SIZE + 1] = {
    [FLOWERS] = {
        "................", "................", "................", "..........w.....",
        ".........wyw..w.", "......g...w..wyw", ".....g.g..g...w.",
        ".....gg..gg.ogg.", "....gggggggook..", "...ggHggmggkkgg.",
        "..HHllmmmMmgGgg.", ".HlllllmmmMMgggg", "HlseslellmmMMgg.",
        "Hllllllllllmmh..", ".HHHhhHHhhHHHH..", "................"
    },
    [EARTH] = {
        "................", "................", "................", "................",
        "................", "................", "..........ook...", ".......m.ooook..",
        "......mmmoook.o.", "....mMmmmmkkmooo", "..HHlmmmmMMmMkmm",
        ".HlllllmmmMMMMmm", "HlseslelllmmMMm.", "Hllllllllllmmmh.",
        ".HHHhhHHhhHHHH..", "................"
    },
    [ICE] = {
        "................", "................", "................", "................",
        "........w.......", "......wwww...i..", ".....wwwwwi.ibi.", "....wwwwwiib.b..",
        "...iwwiiiubb.ib.", "...ubbiiibbmbwww", "..HHluuummuubibi",
        ".Hlllllmmmuuuuub", "Hlseslellwwuubu.", "Hllllllllliuuh..",
        ".HHHhhHHhhHHHH..", "................"
    },
    [BARE] = {
        "................", "................", "................", "................",
        "................", "................", "................", "................",
        "................", "................", "....HHHHHhhh....",
        "..HHlllllllhhh..", ".Hlseslelllllhh.", "Hlllllllllllllh.",
        ".HHHhhHHhhHHHH..", "................"
    }
};

static const unsigned char palette[128] = {
    ['H'] = 250, ['h'] = 243, ['l'] = 246, ['s'] = 252, ['i'] = 153, ['e'] = 230,
    ['g'] = 106, ['G'] = 64, ['w'] = 255, ['y'] = 221, ['m'] = 137,
    ['M'] = 94, ['o'] = 249, ['k'] = 240, ['b'] = 110, ['u'] = 67
};

static const unsigned char surface[][3] = {
    [GRASS] = {64, 70, 106}, [SOIL] = {94, 130, 137},
    [SNOW] = {152, 189, 255}, [STONE] = {238, 242, 245}
};
static const unsigned char ground[][3] = {
    [GRASS] = {58, 94, 100}, [SOIL] = {58, 94, 95},
    [SNOW] = {60, 67, 103}, [STONE] = {236, 237, 239}
};

static volatile sig_atomic_t stopped;

static void stop(int signal_number)
{
    (void)signal_number;
    stopped = 1;
}

static enum Terrain terrain_at(int world_x)
{
    return (world_x % WORLD + WORLD) % WORLD / ZONE;
}

static enum Coat coat_at(int distance, int pause)
{
    if (distance >= RESET_X && (distance > RESET_X || pause < 0 || pause >= 6))
        return BARE;
    return (enum Coat)terrain_at(distance);
}

static void draw_land(unsigned char screen[HEIGHT][WIDTH], int distance)
{
    for (int x = 0; x < WIDTH; x++) {
        int world_x = distance + SLIME_X - x;
        int seed = (world_x + WORLD) % WORLD;
        enum Terrain terrain = terrain_at(world_x);
        for (int y = 0; y < HEIGHT; y++) {
            if (y < GROUND_Y - 1) {
                // 控えめな点を流し、地面と同じ方向にスクロールさせる。
                screen[y][x] = (seed * 17 + y * 11) % 139 == 2 ? 60 : 235;
            } else if (y == GROUND_Y - 1) {
                screen[y][x] = seed % 7 == 0 ? surface[terrain][1] : 235;
            } else if (y == GROUND_Y) {
                screen[y][x] = surface[terrain][(seed * 13 % 11) % 3];
            } else {
                screen[y][x] = ground[terrain][(seed * 13 + y * 17) % 11 % 3];
            }
        }
    }
}

static void draw_slime(unsigned char screen[HEIGHT][WIDTH], enum Coat coat,
                       int crawl, int pause)
{
    // 頭を伸ばすコマと、尾を引き寄せるコマで幅と高さを変える。
    static const int widths[] = {14, 15, 16, 15};
    static const int heights[] = {12, 11, 10, 11};
    int width = widths[crawl];
    int height = heights[crawl];
    int x0 = SLIME_X + (crawl == 0);

    if (pause >= 0 && pause < 6) {
        width = 15;
        height = 12 + pause;
        x0 = SLIME_X;
    } else if (pause >= 6 && pause < 8) {
        width = 16;
        height = 9;
        x0 = SLIME_X - 1;
    }
    if (height > SIZE) height = SIZE;

    // 下端を固定して、体を伸縮させても接地したままにする。
    const int source_top = 3;
    const int source_height = 12;
    for (int y = 0; y < height; y++) {
        int source_y = source_top + y * (source_height - 1) / (height - 1);
        int dest_y = GROUND_Y - height + y;
        for (int x = 0; x < width; x++) {
            int source_x = (x * (SIZE - 1) + (width - 1) / 2) / (width - 1);
            char pixel = sprites[coat][source_y][source_x];
            if (pixel != '.')
                screen[dest_y][x0 + x] = palette[(unsigned char)pixel];
        }
    }
}

static void draw_snow_burst(unsigned char screen[HEIGHT][WIDTH], int pause)
{
    static const int start_x[] = {15, 17, 20, 22, 24, 25, 28};
    static const int spread[] = {-2, -1, -1, 0, 1, 2, 2};
    int age = pause - 6;
    for (int i = 0; i < 7; i++) {
        int x = start_x[i] + spread[i] * age;
        int y = 7 + (i * 7 % 4) - age + age * age / 4;
        if (x >= 0 && x < WIDTH && y < GROUND_Y)
            screen[y][x] = i % 2 ? 255 : 153;
    }
}

static void show_frame(unsigned char screen[HEIGHT][WIDTH])
{
    fputs("\033[H", stdout);
    for (int y = 0; y < HEIGHT; y++) {
        int previous = -1;
        for (int x = 0; x < WIDTH; x++) {
            int color = screen[y][x];
            if (color != previous) {
                printf("\033[48;5;%dm", color);
                previous = color;
            }
            fputs("  ", stdout);
        }
        fputs("\033[0m\033[K", stdout);
        if (y != HEIGHT - 1) putchar('\n');
    }
    fflush(stdout);
}

static pid_t play_theme(const char *path)
{
    pid_t player = fork();
    if (player == 0) {
        execlp("afplay", "afplay", path, (char *)NULL);
        _exit(127);
    }
    if (player < 0) perror("afplay");
    return player;
}

int main(int argc, char **argv)
{
    bool once = false;
    bool mute = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--once") == 0) once = true;
        else if (strcmp(argv[i], "--mute") == 0) mute = true;
        else if (strcmp(argv[i], "--help") == 0) {
            show_usage(stdout, argv[0]);
            return 0;
        } else {
            show_usage(stderr, argv[0]);
            return 2;
        }
    }

    struct sigaction action = {0};
    action.sa_handler = stop;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    char audio[] = "/tmp/kadai-theme-XXXXXX";
    pid_t player = -1;
    bool remove_audio = false;
    if (!mute) {
        if (access("/usr/bin/afplay", X_OK) != 0) {
            fputs("音声再生には macOS の afplay が必要です。\n", stderr);
        } else {
            int fd = mkstemp(audio);
            if (fd < 0) {
                perror("theme");
            } else {
                close(fd);
                remove_audio = true;
                mml_to_wav(theme, audio);
                player = play_theme(audio);
            }
        }
    }

    static char output[8192];
    setvbuf(stdout, output, _IOFBF, sizeof(output));
    fputs("\033[?1049h\033[?25l\033[?7l\033[2J", stdout);
    const struct timespec delay = {0, FRAME_MS * 1000000L};
    // 2コマで地面が1マス進む。雪の途中だけ足を止めてリセットする。
    const int reset_frame = RESET_X * 2;
    const int cycle_frames = WORLD * 2 + PAUSE_FRAMES;

    for (int frame = 0; !stopped; frame = (frame + 1) % cycle_frames) {
        int pause = frame - reset_frame;
        int walking_frame = frame;
        if (pause >= PAUSE_FRAMES) {
            walking_frame -= PAUSE_FRAMES;
            pause = -1;
        } else if (pause >= 0) {
            walking_frame = reset_frame;
        }
        int distance = walking_frame / 2;
        unsigned char screen[HEIGHT][WIDTH];
        draw_land(screen, distance);
        draw_slime(screen, coat_at(distance, pause), walking_frame % 4, pause);
        if (pause >= 6) draw_snow_burst(screen, pause);
        show_frame(screen);

        if (player > 0) {
            int status;
            if (waitpid(player, &status, WNOHANG) == player) {
                player = WIFEXITED(status) && WEXITSTATUS(status) == 0
                       ? play_theme(audio) : -1;
            }
        }
        nanosleep(&delay, NULL);
        if (once && frame == cycle_frames - 1) break;
    }
    fputs("\033[0m\033[?7h\033[?25h\033[?1049l", stdout);
    fflush(stdout);
    if (player > 0) {
        kill(player, SIGTERM);
        while (waitpid(player, NULL, 0) < 0 && errno == EINTR) {}
    }
    if (remove_audio) unlink(audio);
    return 0;
}
