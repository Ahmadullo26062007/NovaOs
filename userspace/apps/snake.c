/* snake — the classic game.
 * Keys: w a s d (or i j k l) to steer, p pause, r restart, q quit. */
#include <nova.h>

#define CELL   20
#define COLS   24
#define ROWS   18
#define TOP    32
#define W      (COLS * CELL)
#define H      (ROWS * CELL + TOP)
#define MAXLEN (COLS * ROWS)

static nova_window win;
static int sx[MAXLEN], sy[MAXLEN], len, dir, next_dir, food_x, food_y, score, best;
static int paused, over;

static const int DX[4] = { 1, 0, -1, 0 };   /* right, down, left, up */
static const int DY[4] = { 0, 1, 0, -1 };

static int occupied(int x, int y)
{
    for (int i = 0; i < len; i++)
        if (sx[i] == x && sy[i] == y)
            return 1;
    return 0;
}

static void place_food(void)
{
    do {
        food_x = (int)(nova_rand() % COLS);
        food_y = (int)(nova_rand() % ROWS);
    } while (occupied(food_x, food_y));
}

static void reset(void)
{
    len = 4;
    for (int i = 0; i < len; i++) {
        sx[i] = COLS / 2 - i;
        sy[i] = ROWS / 2;
    }
    dir = next_dir = 0;
    score = 0;
    over = paused = 0;
    place_food();
}

static void cell(int x, int y, uint32_t c)
{
    nova_fill_rect(&win, x * CELL + 1, TOP + y * CELL + 1, CELL - 2, CELL - 2, c);
}

static void draw(void)
{
    nova_clear(&win, NOVA_RGB(16, 20, 32));
    nova_fill_rect(&win, 0, 0, W, TOP, NOVA_RGB(30, 38, 62));
    char hud[64];
    snprintf(hud, sizeof(hud), "Score %d   Best %d", score, best);
    nova_draw_text(&win, 10, 8, hud, NOVA_RGB(236, 240, 248), 1);
    nova_draw_text(&win, W - nova_text_width("WASD  P  R  Q", 1) - 10, 8,
                   "WASD  P  R  Q", NOVA_RGB(130, 140, 170), 1);

    cell(food_x, food_y, NOVA_RGB(240, 80, 90));
    for (int i = len - 1; i >= 0; i--)
        cell(sx[i], sy[i], i == 0 ? NOVA_RGB(120, 230, 140) : NOVA_RGB(70, 180, 100));

    if (over || paused) {
        const char *msg = over ? "GAME OVER - press R" : "PAUSED";
        int tw = nova_text_width(msg, 2);
        nova_fill_rect(&win, (W - tw) / 2 - 12, H / 2 - 22, tw + 24, 44, NOVA_RGB(0, 0, 0));
        nova_draw_text(&win, (W - tw) / 2, H / 2 - 16, msg, NOVA_RGB(255, 255, 255), 2);
    }
    nova_window_present(&win);
}

static void step(void)
{
    /* No reversing into yourself. */
    if ((next_dir + 2) % 4 != dir)
        dir = next_dir;
    int nx = sx[0] + DX[dir], ny = sy[0] + DY[dir];
    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS || occupied(nx, ny)) {
        over = 1;
        if (score > best)
            best = score;
        printf("snake: game over, score %d\n", score);
        nova_play_tone(196, 350);
        return;
    }
    int grow = nx == food_x && ny == food_y;
    if (grow && len < MAXLEN)
        len++;
    for (int i = len - 1; i > 0; i--) {
        sx[i] = sx[i - 1];
        sy[i] = sy[i - 1];
    }
    sx[0] = nx;
    sy[0] = ny;
    if (grow) {
        score += 10;
        printf("snake: score %d\n", score);
        nova_play_tone(880, 70);
        place_food();
    }
}

int main(void)
{
    if (nova_window_open(&win, W, H, "Snake") < 0) {
        printf("snake: no desktop\n");
        return 1;
    }
    nova_srand((uint32_t)uptime_ms() * 2654435761u);
    reset();
    draw();
    printf("snake: started (pid %d)\n", getpid());

    uint64_t last = uptime_ms();
    for (;;) {
        struct nova_event ev;
        while (nova_window_event(&win, &ev) == 1) {
            if (ev.type == EV_CLOSE) {
                printf("snake: bye\n");
                return 0;
            }
            if (ev.type != EV_KEY)
                continue;
            int nd = -1;
            switch (ev.data) {
            case 'd': case 'l': nd = 0; break;
            case 's': case 'k': nd = 1; break;
            case 'a': case 'j': nd = 2; break;
            case 'w': case 'i': nd = 3; break;
            case 'p': paused = !paused; draw(); break;
            case 'r': reset(); draw(); break;
            case 'q': printf("snake: bye\n"); return 0;
            default: break;
            }
            if (nd >= 0) {
                next_dir = nd;
                printf("snake: direction %c\n", (char)ev.data);
            }
        }
        if (!paused && !over && uptime_ms() - last >= 120) {
            last = uptime_ms();
            step();
            draw();
        }
        sleep_ms(5);
    }
}
