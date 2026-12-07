#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#define MAXT          300
#define SUCCESS_KEYS  100
#define REPEAT1       1000
#define REPEAT2       200
#define BUILD_REPEAT  500
#define FINE_MAX      2000

typedef struct {
    int *max;
    int *start;
    int m;
} Index;

typedef struct {
    double comp_all, comp_loc, time_all, time_loc, probes;
} Stat;

static const int M_LIST[] = {1, 2, 5, 10, 20, 50, 100, 150, 200, 300, 500, 1000, 2000, 5000};
#define NM ((int)(sizeof(M_LIST) / sizeof(M_LIST[0])))

static long long g_comp = 0, g_probes = 0;
static volatile long long g_sink = 0;
static unsigned long long rng_state = 20240601ULL;

static unsigned long long next_rand(void) {
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 2685821657736338717ULL;
}

static double now_us(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000000.0 / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000.0 + ts.tv_nsec / 1000.0;
#endif
}

static int cmp3(int x, int y) {
    g_comp++;
    return (x > y) - (x < y);
}

static int int_cmp(const void *x, const void *y) {
    return *(const int *)x - *(const int *)y;
}

static int binary_search(const int *a, int n, int key) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int c = cmp3(key, a[mid]);
        g_probes++;
        if (c == 0) return mid;
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return -1;
}

static int interpolation_search(const int *a, int n, int key) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int c = cmp3(key, a[lo]);
        if (c < 0) return -1;
        if (c == 0) return lo;
        c = cmp3(key, a[hi]);
        if (c > 0) return -1;
        if (c == 0) return hi;
        {
            int pos = lo + (int)((long long)(key - a[lo]) * (hi - lo) / (a[hi] - a[lo]));
            g_probes++;
            c = cmp3(key, a[pos]);
            if (c == 0) return pos;
            if (c < 0) hi = pos - 1;
            else lo = pos + 1;
        }
    }
    return -1;
}

static void collect(const int *a, int n, int key, int pos, int *left, int *right) {
    int l = pos, r = pos;
    while (l > 0 && cmp3(key, a[l - 1]) == 0) l--;
    while (r < n - 1 && cmp3(key, a[r + 1]) == 0) r++;
    *left = l;
    *right = r;
}

static void build_index(const int *a, int n, int m, Index *ix) {
    int b;
    for (b = 0; b < m; b++) {
        ix->start[b] = (int)((long long)b * n / m);
        ix->max[b] = a[(int)((long long)(b + 1) * n / m) - 1];
    }
    ix->m = m;
}

static int index_search(const int *a, int n, const Index *ix, int key, int *left, int *right, long long *part) {
    int b = 0, i, r, c;
    long long c0 = g_comp;
    while (b < ix->m && cmp3(key, ix->max[b]) > 0) b++;
    part[0] = g_comp - c0;
    part[1] = part[2] = 0;
    if (b >= ix->m) return 0;
    i = ix->start[b];
    for (;;) {
        c = cmp3(key, a[i]);
        if (c > 0) i++;
        else break;
    }
    part[1] = g_comp - c0 - part[0];
    if (c != 0) return 0;
    r = i;
    while (r < n - 1 && cmp3(key, a[r + 1]) == 0) r++;
    part[2] = g_comp - c0 - part[0] - part[1];
    *left = i;
    *right = r;
    return 1;
}

static int expected_range(const int *a, int n, int key, int *l, int *r) {
    int i;
    *l = -1;
    *r = -1;
    for (i = 0; i < n; i++)
        if (a[i] == key) {
            if (*l < 0) *l = i;
            *r = i;
        }
    return *l >= 0;
}

static int run_one(int method, const int *a, int n, int key, int do_collect, int *left, int *right) {
    int pos = method == 0 ? binary_search(a, n, key) : interpolation_search(a, n, key);
    if (pos >= 0 && do_collect) collect(a, n, key, pos, left, right);
    return pos;
}

static void measure_method(int method, const int *a, int n, const int *keys, int nk, Stat *st, int *ok) {
    int i, r, l, rt, el, er, found;
    double t0, t1;
    memset(st, 0, sizeof(Stat));
    for (i = 0; i < nk; i++) {
        int pos;
        g_comp = 0;
        g_probes = 0;
        pos = run_one(method, a, n, keys[i], 0, &l, &rt);
        st->comp_loc += (double)g_comp;
        st->probes += (double)g_probes;
        if (pos >= 0) collect(a, n, keys[i], pos, &l, &rt);
        st->comp_all += (double)g_comp;
        found = expected_range(a, n, keys[i], &el, &er);
        if ((pos >= 0) != found || (found && (l != el || rt != er))) *ok = 0;

        t0 = now_us();
        for (r = 0; r < REPEAT1; r++) g_sink += run_one(method, a, n, keys[i], 0, &l, &rt);
        t1 = now_us();
        st->time_loc += (t1 - t0) / REPEAT1;
        t0 = now_us();
        for (r = 0; r < REPEAT1; r++) g_sink += run_one(method, a, n, keys[i], 1, &l, &rt);
        t1 = now_us();
        st->time_all += (t1 - t0) / REPEAT1;
    }
    st->comp_all /= nk;
    st->comp_loc /= nk;
    st->time_all /= nk;
    st->time_loc /= nk;
    st->probes /= nk;
}

static void blend(const Stat *s, int ns, const Stat *f, int nf, Stat *out) {
    int t = ns + nf;
    out->comp_all = (s->comp_all * ns + f->comp_all * nf) / t;
    out->comp_loc = (s->comp_loc * ns + f->comp_loc * nf) / t;
    out->time_all = (s->time_all * ns + f->time_all * nf) / t;
    out->time_loc = (s->time_loc * ns + f->time_loc * nf) / t;
    out->probes = (s->probes * ns + f->probes * nf) / t;
}

static void experiment1(const char *title, const int *a, int n, const int *succ, int ns,
                        const int *fail, int nf, int *ok) {
    static const char *NAMES[2] = {"Binary Search", "Interpolation Search"};
    Stat s[2], f[2], all[2];
    int k;
    for (k = 0; k < 2; k++) {
        measure_method(k, a, n, succ, ns, &s[k], ok);
        if (nf > 0) measure_method(k, a, n, fail, nf, &f[k], ok);
        else memset(&f[k], 0, sizeof(Stat));
        blend(&s[k], ns, &f[k], nf, &all[k]);
    }
    printf("%s\n", title);
    printf("(keys: %d success + %d failure, each searched %d times)\n\n", ns, nf, REPEAT1);
    printf("Method                Avg.Comparisons    Avg.Time(us)\n");
    printf("------------------------------------------------------\n");
    for (k = 0; k < 2; k++)
        printf("%-22s%-19.2f%.4f\n", NAMES[k], all[k].comp_all, all[k].time_all);
    printf("\nDetail                Success cmp   Failure cmp   Locate cmp   Locate time(us)   Probes\n");
    for (k = 0; k < 2; k++)
        printf("%-22s%-14.2f%-14.2f%-13.2f%-18.4f%.2f\n", NAMES[k], s[k].comp_all,
               f[k].comp_all, all[k].comp_loc, all[k].time_loc, all[k].probes);
    printf("\n");
}

static int run_index(const int *a, int n, Index *ix, int m, const int *keys, int nk,
                     double part[3], double *time_total, double *time_table, int timed, int *ok) {
    int i, r, l = 0, rt = 0, el, er, found, got;
    long long p[3];
    double t0, t1, tt = 0, tb = 0;
    build_index(a, n, m, ix);
    part[0] = part[1] = part[2] = 0;
    for (i = 0; i < nk; i++) {
        g_comp = 0;
        got = index_search(a, n, ix, keys[i], &l, &rt, p);
        part[0] += (double)p[0];
        part[1] += (double)p[1];
        part[2] += (double)p[2];
        found = expected_range(a, n, keys[i], &el, &er);
        if (got != found || (found && (l != el || rt != er))) *ok = 0;
        if (timed) {
            t0 = now_us();
            for (r = 0; r < REPEAT2; r++) {
                g_sink += index_search(a, n, ix, keys[i], &l, &rt, p);
            }
            t1 = now_us();
            tt += (t1 - t0) / REPEAT2;
            t0 = now_us();
            for (r = 0; r < REPEAT2; r++) {
                int b = 0;
                while (b < ix->m && cmp3(keys[i], ix->max[b]) > 0) b++;
                g_sink += b;
            }
            t1 = now_us();
            tb += (t1 - t0) / REPEAT2;
        }
    }
    for (i = 0; i < 3; i++) part[i] /= nk;
    *time_total = tt / nk;
    *time_table = tb / nk;
    return 0;
}

int main(int argc, char **argv) {
    const char *paths[] = {"dataset_id_ascending.csv", "dataset_id_ascending__1_.csv"};
    FILE *fp = NULL;
    char line[256];
    int *a, *u, n = 0, i, j, k1, e1, m1, ok = 1, nfail = 0, bins[10] = {0};
    int succ[SUCCESS_KEYS], fail[MAXT], allkeys[SUCCESS_KEYS + MAXT], cnt[MAXT] = {0};
    int dmin, dmax, distinct = 0, dupmax = 0;
    Index ix;

    if (argc > 1) fp = fopen(argv[1], "r");
    for (i = 0; fp == NULL && i < 2; i++) fp = fopen(paths[i], "r");
    if (fp == NULL) {
        printf("CSV file not found. Usage: %s <csv path>\n", argv[0]);
        return 1;
    }
    while (fgets(line, sizeof(line), fp)) n++;
    rewind(fp);
    a = (int *)malloc(sizeof(int) * (size_t)n);
    u = (int *)malloc(sizeof(int) * (size_t)n);
    n = 0;
    if (fgets(line, sizeof(line), fp) == NULL) return 1;
    while (fgets(line, sizeof(line), fp))
        if (sscanf(line, "%*d,%*[^,],%*c,%d,%d,%d", &k1, &e1, &m1) == 3) a[n++] = k1 + e1 + m1;
    fclose(fp);
    qsort(a, (size_t)n, sizeof(int), int_cmp);

    for (i = 0; i < n; i++) cnt[a[i]]++;
    dmin = a[0];
    dmax = a[n - 1];
    for (i = 0; i < MAXT; i++) {
        if (cnt[i] > 0) distinct++;
        if (cnt[i] > dupmax) dupmax = cnt[i];
        bins[i / 30] += cnt[i];
    }
    printf("Students : %d\n", n);
    printf("Total score : min %d, max %d, distinct %d, max duplicates %d, avg duplicates %.1f\n",
           dmin, dmax, distinct, dupmax, (double)n / distinct);
    printf("Histogram (bin width 30, starting at 0) :");
    for (i = 0; i < 10; i++) printf(" %d", bins[i]);
    printf("\n\n");

    for (i = 0; i < SUCCESS_KEYS; i++) succ[i] = a[next_rand() % (unsigned long long)n];
    for (i = 0; i < MAXT; i++)
        if (cnt[i] == 0 && i <= 297) fail[nfail++] = i;
    memcpy(allkeys, succ, sizeof(int) * SUCCESS_KEYS);
    memcpy(allkeys + SUCCESS_KEYS, fail, sizeof(int) * (size_t)nfail);

    printf("[Experiment 1]\n");
    experiment1("Student total scores (sorted)", a, n, succ, SUCCESS_KEYS, fail, nfail, &ok);

    for (i = 0; i < n; i++) u[i] = (int)(next_rand() % 298);
    qsort(u, (size_t)n, sizeof(int), int_cmp);
    for (i = 0; i < SUCCESS_KEYS; i++) succ[i] = u[next_rand() % (unsigned long long)n];
    printf("[Supplementary] Same size, total scores replaced by uniform random values 0~297\n");
    experiment1("Uniform totals (sorted)", u, n, succ, SUCCESS_KEYS, fail, 0, &ok);
    for (i = 0; i < SUCCESS_KEYS; i++) succ[i] = allkeys[i];

    ix.max = (int *)malloc(sizeof(int) * (size_t)n);
    ix.start = (int *)malloc(sizeof(int) * (size_t)n);

    printf("[Experiment 2]\n");
    printf("(keys: %d success + %d failure, each searched %d times, index build repeated %d times)\n\n",
           SUCCESS_KEYS, nfail, REPEAT2, BUILD_REPEAT);
    printf("Index Size (m)    Avg.Comparisons    Avg.Time(us)\n");
    printf("------------------------------------------------\n");
    {
        double rows[NM][7];
        int best_t = 0;
        for (j = 0; j < NM; j++) {
            double part[3], tt, tb, tbuild, t0;
            int m = M_LIST[j];
            run_index(a, n, &ix, m, allkeys, SUCCESS_KEYS + nfail, part, &tt, &tb, 1, &ok);
            t0 = now_us();
            for (i = 0; i < BUILD_REPEAT; i++) {
                build_index(a, n, m, &ix);
                g_sink += ix.max[0];
            }
            tbuild = (now_us() - t0) / BUILD_REPEAT;
            rows[j][0] = part[0];
            rows[j][1] = part[1];
            rows[j][2] = part[2];
            rows[j][3] = part[0] + part[1] + part[2];
            rows[j][4] = tt;
            rows[j][5] = tb;
            rows[j][6] = tbuild;
            if (tt < rows[best_t][4]) best_t = j;
            printf("%-18d%-19.2f%.4f\n", m, rows[j][3], tt);
        }
        printf("\nDetail (m)   Table cmp   Block cmp   Duplicate cmp   Table time(us)   Build time(us)\n");
        for (j = 0; j < NM; j++)
            printf("%-13d%-12.2f%-12.2f%-16.2f%-17.4f%.4f\n", M_LIST[j], rows[j][0], rows[j][1],
                   rows[j][2], rows[j][5], rows[j][6]);
        {
            int best_m = 1;
            double best_c = 1e18, part[3], tt, tb;
            for (i = 1; i <= FINE_MAX; i++) {
                run_index(a, n, &ix, i, allkeys, SUCCESS_KEYS + nfail, part, &tt, &tb, 0, &ok);
                if (part[0] + part[1] + part[2] < best_c) {
                    best_c = part[0] + part[1] + part[2];
                    best_m = i;
                }
            }
            printf("\nBest Index Size (fewest comparisons, m = 1~%d) : %d (%.2f comparisons)\n",
                   FINE_MAX, best_m, best_c);
            printf("Best Index Size (shortest time, among the table above) : %d\n", M_LIST[best_t]);
        }
    }
    printf("\nAll search results verified : %s\n", ok ? "YES" : "NO");

    free(a);
    free(u);
    free(ix.max);
    free(ix.start);
    return 0;
}
