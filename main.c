/*
 * ASIS - Asisten Pribadi Berbasis Perintah (aplikasi web, ditulis dengan C)
 * ---------------------------------------------------------------------------
 * Cara kerja singkat:
 *   1. Server HTTP dibuat sendiri dari socket (winsock di Windows).
 *   2. User mengetik perintah teks, mis: "tugas laporan UAS deadline besok prioritas tinggi"
 *   3. Perintah dipecah (tokenize) lalu dianalisis (parser) -> tugas / pengeluaran / pengingat.
 *   4. Data disimpan di array of struct + file teks (folder data/).
 *   5. Daftar diurutkan dengan insertion sort buatan sendiri (pembanding = function pointer).
 *   6. UI (HTML/CSS/JS di folder public/) mengambil data lewat /api/data.
 *
 * Compile (Windows, MinGW) : gcc main.c -o asis.exe -lws2_32
 * Compile (Linux/Mac)      : gcc main.c -o asis
 * Jalankan                 : asis.exe            lalu buka http://localhost:8080
 */
#define _CRT_SECURE_NO_WARNINGS
#define _CRT_NONSTDC_NO_WARNINGS

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <stdarg.h>

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <direct.h>
  #ifdef _MSC_VER
    #pragma comment(lib, "ws2_32.lib")
  #endif
  typedef int socklen_compat;
  #define CLOSESOCK closesocket
  #define MKDIR(p) _mkdir(p)
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <sys/stat.h>
  #include <sys/select.h>
  #include <signal.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  typedef int SOCKET;
  typedef socklen_t socklen_compat;
  #define INVALID_SOCKET (-1)
  #define CLOSESOCK close
  #define MKDIR(p) mkdir(p, 0755)
#endif

/* ========================= konstanta & struktur data ===================== */
#define DEFAULT_PORT 8080
#define MAX_ITEM     200
#define LEN_TEXT     100
#define REQ_MAX      16384
#define MAX_TOKEN    201          /* 400 karakter = paling banyak 200 kata */

#define FILE_TUGAS "data/tugas.txt"
#define FILE_KELUAR "data/pengeluaran.txt"
#define FILE_INGAT "data/pengingat.txt"

typedef struct {
    int  id;
    char judul[LEN_TEXT];
    int  deadline;     /* yyyymmdd, 0 = tanpa deadline */
    int  prioritas;    /* 1 rendah, 2 sedang, 3 tinggi */
    int  selesai;      /* 0/1 */
} Tugas;

typedef struct {
    int  id;
    char ket[LEN_TEXT];
    long nominal;      /* rupiah */
    int  tanggal;      /* yyyymmdd */
} Pengeluaran;

typedef struct {
    int  id;
    char acara[LEN_TEXT];
    int  tanggal;      /* yyyymmdd */
    int  jam;          /* hhmm, mis 930 = 09:30 */
} Pengingat;

static Tugas       tugas[MAX_ITEM];
static Pengeluaran keluar[MAX_ITEM];
static Pengingat   ingat[MAX_ITEM];
static int n_tugas = 0, n_keluar = 0, n_ingat = 0;

static const char *NAMA_PRIO[] = { "", "rendah", "sedang", "tinggi" };

typedef struct { int ok; char msg[1536]; } Result;

/* ============================== utilitas string ========================== */
static void trim(char *s) {
    size_t n = strlen(s), i = 0;
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

/* salin teks, buang karakter yang merusak format file ('|' dan karakter kontrol) */
static void copy_clean(char *dst, const char *src, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '|' || c < 32) c = ' ';
        dst[j++] = (char)c;
    }
    /* kalau terpotong di tengah karakter UTF-8 (mis. emoji), buang karakter itu utuh */
    if (j > 0 && ((unsigned char)src[j] & 0xC0) == 0x80) {
        while (j > 0 && ((unsigned char)dst[j - 1] & 0xC0) == 0x80) j--;
        if (j > 0) j--;
    }
    dst[j] = 0;
    trim(dst);
}

static int ieq(const char *a, const char *b) {          /* sama, tanpa peduli huruf besar/kecil */
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int icmp(const char *a, const char *b) {
    while (*a && *b) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d) return d;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int is_number(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static void res_set(Result *r, int ok, const char *fmt, ...) {
    va_list ap;
    r->ok = ok;
    va_start(ap, fmt);
    vsnprintf(r->msg, sizeof r->msg, fmt, ap);
    va_end(ap);
}

static void res_add(Result *r, const char *fmt, ...) {   /* tambah teks di belakang pesan */
    size_t len = strlen(r->msg);
    va_list ap;
    if (len >= sizeof r->msg - 1) return;
    va_start(ap, fmt);
    vsnprintf(r->msg + len, sizeof r->msg - len, fmt, ap);
    va_end(ap);
}

static void fmt_rp(long v, char *out, size_t cap) {      /* 1250000 -> "Rp1.250.000" */
    char tmp[32], res[48];
    int len, k = 0;
    snprintf(tmp, sizeof tmp, "%ld", v < 0 ? -v : v);
    len = (int)strlen(tmp);
    if (v < 0) res[k++] = '-';
    res[k++] = 'R'; res[k++] = 'p';
    for (int i = 0; i < len; i++) {
        if (i > 0 && (len - i) % 3 == 0) res[k++] = '.';
        res[k++] = tmp[i];
    }
    res[k] = 0;
    snprintf(out, cap, "%s", res);
}

/* ================================ tanggal ================================ */
static int ymd(int y, int m, int d) { return y * 10000 + m * 100 + d; }

static int valid_date(int y, int m, int d) {
    static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int maxd;
    if (y < 2000 || y > 2100 || m < 1 || m > 12 || d < 1) return 0;
    maxd = dim[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) maxd = 29;
    return d <= maxd;
}

static int today_ymd(void) {
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    return ymd(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
}

static int now_hhmm(void) {
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    return lt->tm_hour * 100 + lt->tm_min;
}

static time_t ymd_to_time(int v) {
    struct tm tmv;
    memset(&tmv, 0, sizeof tmv);
    tmv.tm_year = v / 10000 - 1900;
    tmv.tm_mon = (v / 100) % 100 - 1;
    tmv.tm_mday = v % 100;
    tmv.tm_hour = 12;                 /* jam 12 supaya aman dari pergeseran DST */
    tmv.tm_isdst = -1;
    return mktime(&tmv);
}

static int add_days(int v, int n) {
    struct tm tmv;
    time_t t = ymd_to_time(v);
    tmv = *localtime(&t);
    tmv.tm_mday += n;
    tmv.tm_isdst = -1;
    mktime(&tmv);                      /* mktime merapikan bulan/tahun otomatis */
    return ymd(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
}

static int days_between(int a, int b) {                  /* b - a, dalam hari */
    double diff = difftime(ymd_to_time(b), ymd_to_time(a));
    return (int)(diff / 86400.0 + (diff >= 0 ? 0.5 : -0.5));
}

static int weekday_of(int v) {                           /* 0 = minggu */
    time_t t = ymd_to_time(v);
    return localtime(&t)->tm_wday;
}

static void fmt_date(int v, char *o, size_t cap) { snprintf(o, cap, "%02d/%02d/%04d", v % 100, (v / 100) % 100, v / 10000); }
static void fmt_iso(int v, char *o, size_t cap)  { snprintf(o, cap, "%04d-%02d-%02d", v / 10000, (v / 100) % 100, v % 100); }
static void fmt_time(int hhmm, char *o, size_t cap) { snprintf(o, cap, "%02d:%02d", hhmm / 100, hhmm % 100); }

static void rel_text(int sisa, char *o, size_t cap) {
    if (sisa < 0)       snprintf(o, cap, "terlambat %d hari", -sisa);
    else if (sisa == 0) snprintf(o, cap, "hari ini");
    else if (sisa == 1) snprintf(o, cap, "besok");
    else                snprintf(o, cap, "%d hari lagi", sisa);
}

/* ============================ sorting manual ============================= */
/* Insertion sort generik: bisa mengurutkan array struct apa saja.
 * Cara urutnya ditentukan oleh function pointer "cmp" (negatif = a sebelum b). */
typedef int (*Comparator)(const void *, const void *);

static void insertion_sort(void *base, int n, size_t size, Comparator cmp) {
    char *arr = (char *)base;
    char *tmp = (char *)malloc(size);
    if (!tmp) return;
    for (int i = 1; i < n; i++) {
        int j = i - 1;
        memcpy(tmp, arr + (size_t)i * size, size);
        while (j >= 0 && cmp(arr + (size_t)j * size, tmp) > 0) {
            memcpy(arr + (size_t)(j + 1) * size, arr + (size_t)j * size, size);
            j--;
        }
        memcpy(arr + (size_t)(j + 1) * size, tmp, size);
    }
    free(tmp);
}

/* tugas yang sudah selesai selalu di bawah */
static int cmp_tugas_deadline(const void *a, const void *b) {
    const Tugas *x = (const Tugas *)a, *y = (const Tugas *)b;
    int dx = x->deadline ? x->deadline : 99999999;
    int dy = y->deadline ? y->deadline : 99999999;
    if (x->selesai != y->selesai) return x->selesai - y->selesai;
    if (dx != dy) return dx < dy ? -1 : 1;
    if (x->prioritas != y->prioritas) return y->prioritas - x->prioritas;
    return x->id - y->id;
}
static int cmp_tugas_prioritas(const void *a, const void *b) {
    const Tugas *x = (const Tugas *)a, *y = (const Tugas *)b;
    int dx = x->deadline ? x->deadline : 99999999;
    int dy = y->deadline ? y->deadline : 99999999;
    if (x->selesai != y->selesai) return x->selesai - y->selesai;
    if (x->prioritas != y->prioritas) return y->prioritas - x->prioritas;
    if (dx != dy) return dx < dy ? -1 : 1;
    return x->id - y->id;
}
static int cmp_tugas_nama(const void *a, const void *b) {
    const Tugas *x = (const Tugas *)a, *y = (const Tugas *)b;
    int c;
    if (x->selesai != y->selesai) return x->selesai - y->selesai;
    c = icmp(x->judul, y->judul);
    return c ? c : x->id - y->id;
}
static int cmp_keluar_terbaru(const void *a, const void *b) {
    const Pengeluaran *x = (const Pengeluaran *)a, *y = (const Pengeluaran *)b;
    if (x->tanggal != y->tanggal) return y->tanggal - x->tanggal;
    return y->id - x->id;
}
static int cmp_ingat_waktu(const void *a, const void *b) {
    const Pengingat *x = (const Pengingat *)a, *y = (const Pengingat *)b;
    if (x->tanggal != y->tanggal) return x->tanggal < y->tanggal ? -1 : 1;
    if (x->jam != y->jam) return x->jam - y->jam;
    return x->id - y->id;
}

static void sort_tugas_by(const char *key) {
    Comparator c = cmp_tugas_deadline;                  /* pilih pembanding lewat function pointer */
    if (key && strcmp(key, "prioritas") == 0) c = cmp_tugas_prioritas;
    else if (key && strcmp(key, "nama") == 0) c = cmp_tugas_nama;
    insertion_sort(tugas, n_tugas, sizeof(Tugas), c);
}

/* ============================ penyimpanan file =========================== */
static int split_fields(char *line, char *out[], int max) {
    int n = 0;
    out[n++] = line;
    for (char *p = line; *p && n < max; p++)
        if (*p == '|') { *p = 0; out[n++] = p + 1; }
    return n;
}

/* Data ditulis ke file sementara dulu (mis. tugas.txt.tmp). File asli baru diganti kalau
 * tulisan sementara sukses, jadi program yang mati di tengah jalan tidak merusak data. */
static FILE *buka_sementara(const char *file) {
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    return fopen(tmp, "w");
}

static int pasang_file(FILE *f, const char *file) {
    char tmp[64];
    int gagal = ferror(f);
    if (fclose(f) != 0) gagal = 1;
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    if (gagal) { remove(tmp); return 0; }
#ifdef _WIN32
    remove(file);                          /* di Windows, rename tidak bisa menimpa file yang ada */
#endif
    return rename(tmp, file) == 0;
}

/* kalau file asli tidak ada (program mati tepat saat diganti), pakai file sementaranya */
static FILE *buka_baca(const char *file) {
    char tmp[64];
    FILE *f = fopen(file, "r");
    if (f) return f;
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    return fopen(tmp, "r");
}

/* return 1 jika ketiga file tersimpan, 0 jika ada yang gagal */
static int save_all(void) {
    FILE *f;
    int ok = 1;
    f = buka_sementara(FILE_TUGAS);
    if (f) {
        for (int i = 0; i < n_tugas; i++)
            fprintf(f, "%d|%s|%d|%d|%d\n", tugas[i].id, tugas[i].judul, tugas[i].deadline, tugas[i].prioritas, tugas[i].selesai);
        if (!pasang_file(f, FILE_TUGAS)) ok = 0;
    } else ok = 0;
    f = buka_sementara(FILE_KELUAR);
    if (f) {
        for (int i = 0; i < n_keluar; i++)
            fprintf(f, "%d|%s|%ld|%d\n", keluar[i].id, keluar[i].ket, keluar[i].nominal, keluar[i].tanggal);
        if (!pasang_file(f, FILE_KELUAR)) ok = 0;
    } else ok = 0;
    f = buka_sementara(FILE_INGAT);
    if (f) {
        for (int i = 0; i < n_ingat; i++)
            fprintf(f, "%d|%s|%d|%d\n", ingat[i].id, ingat[i].acara, ingat[i].tanggal, ingat[i].jam);
        if (!pasang_file(f, FILE_INGAT)) ok = 0;
    } else ok = 0;
    return ok;
}

/* dipanggil setelah pesan sukses dibuat: kalau gagal simpan, pesannya diganti */
static void simpan(Result *r) {
    if (!save_all())
        res_set(r, 0, "GAGAL menyimpan ke file! Perubahan hanya ada di memori dan hilang kalau server dimatikan. Cek folder data/.");
}

/* isi file bisa saja rusak atau diedit manual, jadi angkanya diperiksa dulu */
static int tanggal_wajar(int v) { return v > 0 && valid_date(v / 10000, (v / 100) % 100, v % 100); }

static void load_all(void) {
    FILE *f;
    char line[512], *fl[8];
    f = buka_baca(FILE_TUGAS);
    if (f) {
        while (n_tugas < MAX_ITEM && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (split_fields(line, fl, 8) < 5) continue;
            tugas[n_tugas].id = atoi(fl[0]);
            copy_clean(tugas[n_tugas].judul, fl[1], LEN_TEXT);
            tugas[n_tugas].deadline = atoi(fl[2]);
            tugas[n_tugas].prioritas = atoi(fl[3]);
            tugas[n_tugas].selesai = atoi(fl[4]) != 0;
            if (tugas[n_tugas].deadline && !tanggal_wajar(tugas[n_tugas].deadline)) tugas[n_tugas].deadline = 0;
            if (tugas[n_tugas].prioritas < 1 || tugas[n_tugas].prioritas > 3) tugas[n_tugas].prioritas = 2;
            n_tugas++;
        }
        fclose(f);
    }
    f = buka_baca(FILE_KELUAR);
    if (f) {
        while (n_keluar < MAX_ITEM && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (split_fields(line, fl, 8) < 4) continue;
            keluar[n_keluar].id = atoi(fl[0]);
            copy_clean(keluar[n_keluar].ket, fl[1], LEN_TEXT);
            keluar[n_keluar].nominal = atol(fl[2]);
            keluar[n_keluar].tanggal = atoi(fl[3]);
            if (keluar[n_keluar].nominal < 0 || keluar[n_keluar].nominal > 2000000000L) keluar[n_keluar].nominal = 0;
            if (!tanggal_wajar(keluar[n_keluar].tanggal)) keluar[n_keluar].tanggal = today_ymd();
            n_keluar++;
        }
        fclose(f);
    }
    f = buka_baca(FILE_INGAT);
    if (f) {
        while (n_ingat < MAX_ITEM && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (split_fields(line, fl, 8) < 4) continue;
            ingat[n_ingat].id = atoi(fl[0]);
            copy_clean(ingat[n_ingat].acara, fl[1], LEN_TEXT);
            ingat[n_ingat].tanggal = atoi(fl[2]);
            ingat[n_ingat].jam = atoi(fl[3]);
            if (!tanggal_wajar(ingat[n_ingat].tanggal)) ingat[n_ingat].tanggal = today_ymd();
            if (ingat[n_ingat].jam < 0 || ingat[n_ingat].jam / 100 > 23 || ingat[n_ingat].jam % 100 > 59) ingat[n_ingat].jam = 800;
            n_ingat++;
        }
        fclose(f);
    }
}

static int next_id_tugas(void)  { int m = 0; for (int i = 0; i < n_tugas;  i++) if (tugas[i].id  > m) m = tugas[i].id;  return m + 1; }
static int next_id_keluar(void) { int m = 0; for (int i = 0; i < n_keluar; i++) if (keluar[i].id > m) m = keluar[i].id; return m + 1; }
static int next_id_ingat(void)  { int m = 0; for (int i = 0; i < n_ingat;  i++) if (ingat[i].id  > m) m = ingat[i].id;  return m + 1; }

static int find_tugas(int id)  { for (int i = 0; i < n_tugas;  i++) if (tugas[i].id  == id) return i; return -1; }
static int find_keluar(int id) { for (int i = 0; i < n_keluar; i++) if (keluar[i].id == id) return i; return -1; }
static int find_ingat(int id)  { for (int i = 0; i < n_ingat;  i++) if (ingat[i].id  == id) return i; return -1; }

/* ============================ PARSER PERINTAH ============================ */
/* Kalimat dipecah jadi token. Tiap bagian (tanggal, jam, prioritas, nominal)
 * "diambil" dari token dan ditandai used[]. Token yang tersisa = judul/keterangan. */
typedef struct {
    char *t[MAX_TOKEN];
    int   used[MAX_TOKEN];
    int   n;
    char  buf[512];
} Tokens;

/* "besok," "tinggi." "25rb." -> buang tanda baca di belakang kata yang dipakai parser.
 * Kata biasa dibiarkan apa adanya supaya judul tidak berubah. */
static void trim_punct(char *w) {
    static const char *kunci[] = { "besok", "bsk", "lusa", "kemarin", "ini", "depan", "lagi",
        "senin", "selasa", "rabu", "kamis", "jumat", "sabtu", "minggu",
        "januari", "februari", "maret", "april", "mei", "juni", "juli", "agustus", "september", "oktober", "november", "desember",
        "jan", "feb", "mar", "apr", "jun", "jul", "agu", "agt", "sep", "sept", "okt", "nov", "des",
        "tinggi", "sedang", "rendah", "rb", "ribu", "jt", "juta", "pagi", "siang", "sore", "malam" };
    char inti[64];
    size_t n = strlen(w);
    int cocok = 0;
    while (n > 0 && strchr(",.;!", w[n - 1])) n--;
    if (n == 0 || w[n] == 0 || n >= sizeof inti) return;
    memcpy(inti, w, n);
    inti[n] = 0;
    for (size_t i = 0; i < n; i++) if (isdigit((unsigned char)inti[i])) cocok = 1;
    for (size_t i = 0; i < sizeof kunci / sizeof kunci[0]; i++) if (ieq(inti, kunci[i])) cocok = 1;
    if (cocok) w[n] = 0;
}

static void tokenize(Tokens *tk, const char *line) {
    char *p;
    snprintf(tk->buf, sizeof tk->buf, "%s", line);
    tk->n = 0;
    for (p = strtok(tk->buf, " \t\r\n"); p && tk->n < MAX_TOKEN; p = strtok(NULL, " \t\r\n")) {
        trim_punct(p);
        tk->t[tk->n] = p;
        tk->used[tk->n] = 0;
        tk->n++;
    }
}

static void join_title(Tokens *tk, char *out, size_t cap) {
    char tmp[512];
    size_t len = 0;
    tmp[0] = 0;
    for (int i = 0; i < tk->n; i++) {
        size_t l;
        if (tk->used[i]) continue;
        l = strlen(tk->t[i]);
        if (len && len + 1 < sizeof tmp) tmp[len++] = ' ';
        for (size_t k = 0; k < l && len + 1 < sizeof tmp; k++) tmp[len++] = tk->t[i][k];
        tmp[len] = 0;
    }
    copy_clean(out, tmp, cap);
}

static int month_from_word(const char *w) {
    static const char *full[12] = { "januari", "februari", "maret", "april", "mei", "juni",
                                    "juli", "agustus", "september", "oktober", "november", "desember" };
    char lw[16];
    size_t len = strlen(w);
    if (len < 3 || len > 9) return 0;
    for (size_t i = 0; i <= len; i++) lw[i] = (char)tolower((unsigned char)w[i]);
    if (strcmp(lw, "agt") == 0 || strcmp(lw, "agu") == 0) return 8;
    if (strcmp(lw, "sept") == 0) return 9;
    for (int m = 0; m < 12; m++)
        if (strncmp(lw, full[m], len) == 0) return m + 1;       /* "des" cocok dengan "desember" */
    return 0;
}

static int weekday_from_word(const char *w) {
    static const char *nama[7] = { "minggu", "senin", "selasa", "rabu", "kamis", "jumat", "sabtu" };
    for (int i = 0; i < 7; i++) if (ieq(w, nama[i])) return i;
    return -1;
}

static int is_unit_word(const char *w) {                 /* "1/2 kg" itu pecahan, bukan tanggal */
    return ieq(w, "kg") || ieq(w, "ons") || ieq(w, "liter") || ieq(w, "ltr") || ieq(w, "porsi") || ieq(w, "lusin");
}

/* Coba baca tanggal mulai token ke-i.
 * lampau = 1 untuk catatan pengeluaran (tanggal tanpa tahun = yang sudah lewat).
 * return: 1 berhasil, 0 bukan tanggal, -1 bentuknya tanggal tapi tidak ada di kalender. */
static int parse_date_at(Tokens *tk, int i, int lampau, int *len, int *out) {
    const char *w = tk->t[i];
    int today = today_ymd(), y = today / 10000;
    *len = 1;

    if (ieq(w, "kemarin")) { *out = add_days(today, -1); return 1; }
    if (ieq(w, "besok") || ieq(w, "bsk")) { *out = add_days(today, 1); return 1; }
    if (ieq(w, "lusa")) { *out = add_days(today, 2); return 1; }
    if (ieq(w, "hari") && i + 1 < tk->n && ieq(tk->t[i + 1], "ini")) { *len = 2; *out = today; return 1; }
    if (ieq(w, "minggu") && i + 1 < tk->n && ieq(tk->t[i + 1], "depan")) { *len = 2; *out = add_days(today, 7); return 1; }

    if (weekday_from_word(w) >= 0) {                   /* "jumat" = jumat terdekat berikutnya */
        int delta = (weekday_from_word(w) - weekday_of(today) + 7) % 7;
        if (lampau) delta = delta ? delta - 7 : 0;    /* pengeluaran: jumat yang lalu */
        else if (delta == 0) delta = 7;
        if (!lampau && i + 1 < tk->n && ieq(tk->t[i + 1], "depan")) *len = 2;   /* "jumat depan" */
        *out = add_days(today, delta);
        return 1;
    }

    if (is_number(w) && strlen(w) <= 4 && i + 2 < tk->n && ieq(tk->t[i + 1], "hari") && ieq(tk->t[i + 2], "lagi")) {
        *len = 3; *out = add_days(today, atoi(w)); return 1;       /* "3 hari lagi" */
    }

    if (strchr(w, '/')) {                              /* 16/12  atau  16/12/2026 */
        int d = 0, m = 0, yy = 0, c, v;
        for (const char *p = w; *p; p++) if (!isdigit((unsigned char)*p) && *p != '/') return 0;
        c = sscanf(w, "%d/%d/%d", &d, &m, &yy);
        if (c < 2) return 0;
        if (c == 2 && i + 1 < tk->n && is_unit_word(tk->t[i + 1])) return 0;
        if (c == 3) { if (yy < 100) yy += 2000; } else yy = y;
        if (!valid_date(yy, m, d)) return -1;
        v = ymd(yy, m, d);
        if (c == 2 && !lampau && v < today && valid_date(yy + 1, m, d)) v = ymd(yy + 1, m, d);
        if (c == 2 && lampau && v > today && valid_date(yy - 1, m, d)) v = ymd(yy - 1, m, d);
        *out = v;
        return 1;
    }

    if (is_number(w) && strlen(w) <= 2 && i + 1 < tk->n) {   /* 16 des  /  16 desember 2027 */
        int m = month_from_word(tk->t[i + 1]);
        if (m) {
            int d = atoi(w), yy = y, eksplisit = 0, v;
            *len = 2;
            if (i + 2 < tk->n && is_number(tk->t[i + 2]) && strlen(tk->t[i + 2]) == 4
                && atoi(tk->t[i + 2]) >= 2020 && atoi(tk->t[i + 2]) <= 2100) {   /* "2000" = nominal, bukan tahun */
                yy = atoi(tk->t[i + 2]); *len = 3; eksplisit = 1;
            }
            if (!valid_date(yy, m, d)) return -1;
            v = ymd(yy, m, d);
            if (!eksplisit && !lampau && v < today && valid_date(yy + 1, m, d)) v = ymd(yy + 1, m, d);
            if (!eksplisit && lampau && v > today && valid_date(yy - 1, m, d)) v = ymd(yy - 1, m, d);
            *out = v;
            return 1;
        }
    }
    return 0;
}

/* return: 1 ketemu, 0 tidak ada, -1 tanggal salah / kata "deadline" tanpa tanggal yang dikenali */
static int extract_date(Tokens *tk, int lampau, int *date) {
    *date = 0;
    for (int i = 0; i < tk->n; i++) {
        int marker, wajib, j, len, d, rc = 0;
        if (tk->used[i]) continue;
        wajib = ieq(tk->t[i], "deadline") || ieq(tk->t[i], "dl");
        marker = wajib || ieq(tk->t[i], "tanggal") || ieq(tk->t[i], "tgl");
        j = i + (marker ? 1 : 0);
        /* lewati kata sambung: "deadline tanggal 18 des", "deadline hari jumat" ("hari ini" tetap utuh) */
        while (wajib && j + 1 < tk->n && (ieq(tk->t[j], "tanggal") || ieq(tk->t[j], "tgl") || ieq(tk->t[j], "pada")
               || (ieq(tk->t[j], "hari") && !ieq(tk->t[j + 1], "ini")))) j++;
        if (j < tk->n && !tk->used[j]) rc = parse_date_at(tk, j, lampau, &len, &d);
        if (rc < 0) return -1;
        if (rc == 1) {
            for (int k = i; k < j + len; k++) tk->used[k] = 1;
            *date = d;
            return 1;
        }
        if (wajib) return -1;
    }
    return 0;
}

static int parse_time_token(const char *s, int *hhmm) {         /* 09.00  9:30  14.45 */
    int h, m, nd = 0;
    const char *p = s;
    while (isdigit((unsigned char)*p)) { p++; nd++; }
    if (nd < 1 || nd > 2 || (*p != '.' && *p != ':')) return 0;
    h = atoi(s);
    p++;
    if (!(isdigit((unsigned char)p[0]) && isdigit((unsigned char)p[1]) && p[2] == 0)) return 0;
    m = atoi(p);
    if (h > 23 || m > 59) return 0;
    *hhmm = h * 100 + m;
    return 1;
}

/* "7 malam" -> 19:00, "3 sore" -> 15:00. Return 1 jika w adalah keterangan waktu. */
static int apply_period(const char *w, int *hhmm) {
    int h = *hhmm / 100, m = *hhmm % 100;
    if (ieq(w, "pagi"))       { if (h == 12) h = 0; }
    else if (ieq(w, "siang")) { if (h >= 1 && h <= 5) h += 12; }
    else if (ieq(w, "sore"))  { if (h < 12) h += 12; }
    else if (ieq(w, "malam")) { if (h == 12) h = 0; else if (h >= 5 && h < 12) h += 12; }
    else return 0;
    *hhmm = h * 100 + m;
    return 1;
}

/* return: 1 ketemu, 0 tidak ada, -1 ada "jam/pukul" tapi angkanya tidak valid */
static int extract_time(Tokens *tk, int *hhmm) {
    for (int i = 0; i < tk->n; i++) {
        int v, akhir = -1;
        if (tk->used[i]) continue;
        if ((ieq(tk->t[i], "jam") || ieq(tk->t[i], "pukul")) && i + 1 < tk->n && !tk->used[i + 1]) {
            const char *nx = tk->t[i + 1];
            if (parse_time_token(nx, &v)) akhir = i + 1;
            else if (is_number(nx) && strlen(nx) <= 2 && atoi(nx) <= 23) { v = atoi(nx) * 100; akhir = i + 1; }
            else if (isdigit((unsigned char)nx[0]) && (is_number(nx) || strchr(nx, '.') || strchr(nx, ':'))) return -1;
        } else if (parse_time_token(tk->t[i], &v)) {
            akhir = i;
        }
        if (akhir < 0) continue;
        for (int k = i; k <= akhir; k++) tk->used[k] = 1;
        if (akhir + 1 < tk->n && !tk->used[akhir + 1] && apply_period(tk->t[akhir + 1], &v)) tk->used[akhir + 1] = 1;
        *hhmm = v;
        return 1;
    }
    return 0;
}

static int extract_priority(Tokens *tk) {                       /* 0 = tidak disebut */
    int prio = 0;
    for (int i = 0; i < tk->n; i++) {
        if (tk->used[i]) continue;
        if (ieq(tk->t[i], "prioritas") || ieq(tk->t[i], "prio")) {
            if (i + 1 >= tk->n) tk->used[i] = 1;
            if (i + 1 < tk->n) {
                const char *v = tk->t[i + 1];
                int found = 1;
                if (ieq(v, "tinggi") || ieq(v, "high") || ieq(v, "penting") || ieq(v, "urgent") || strcmp(v, "3") == 0) prio = 3;
                else if (ieq(v, "sedang") || ieq(v, "biasa") || ieq(v, "normal") || strcmp(v, "2") == 0) prio = 2;
                else if (ieq(v, "rendah") || ieq(v, "santai") || ieq(v, "low") || strcmp(v, "1") == 0) prio = 1;
                else found = 0;
                if (!found) continue;              /* "tentukan prioritas kerja" = bagian judul */
                tk->used[i] = tk->used[i + 1] = 1;
            }
            break;
        }
    }
    return prio;
}

static int is_money_suffix(const char *s) {
    return ieq(s, "rb") || ieq(s, "k") || ieq(s, "ribu") || ieq(s, "jt") || ieq(s, "juta");
}

/* 25rb  25k  25.000  1,5jt  Rp25000  "25 rb" -> rupiah */
static int parse_money(const char *tok, const char *next, long *out, int *pakai_next) {
    const char *p = tok, *suf;
    char num[32], clean[32];
    int k = 0, c = 0;
    double mult = 1.0, val;
    *pakai_next = 0;
    if (tolower((unsigned char)p[0]) == 'r' && tolower((unsigned char)p[1]) == 'p') { p += 2; if (*p == '.') p++; }
    while (*p && (isdigit((unsigned char)*p) || *p == '.' || *p == ',') && k < 31) num[k++] = *p++;
    num[k] = 0;
    if (k == 0 || !isdigit((unsigned char)num[0])) return 0;
    suf = p;
    if (strcmp(suf, "-") == 0 && num[k - 1] == ',') { num[k - 1] = 0; suf = ""; }   /* 25.000,- */
    if (*suf == 0 && next && is_money_suffix(next)) { suf = next; *pakai_next = 1; }
    if (*suf) {
        if (ieq(suf, "rb") || ieq(suf, "k") || ieq(suf, "ribu")) mult = 1000.0;
        else if (ieq(suf, "jt") || ieq(suf, "juta")) mult = 1000000.0;
        else return 0;
    }
    if (mult > 1.0) {                                   /* 1,5jt -> koma = desimal */
        const char *dot = strchr(num, '.');             /* 1.500rb -> titik diikuti 3 angka = ribuan */
        int ribuan = mult == 1000.0 && dot && strspn(dot + 1, "0123456789") == 3;
        for (int i = 0; num[i]; i++) {
            if (ribuan && num[i] == '.') continue;
            clean[c++] = (num[i] == ',') ? '.' : num[i];
        }
    } else {                                            /* 25.000 -> titik = pemisah ribuan */
        const char *koma = strrchr(num, ',');           /* 25.000,00 -> ",00" itu sen, dibuang */
        size_t batas = strlen(num);
        if (koma && strlen(koma + 1) >= 1 && strlen(koma + 1) <= 2) batas = (size_t)(koma - num);
        for (size_t i = 0; i < batas; i++) if (isdigit((unsigned char)num[i])) clean[c++] = num[i];
    }
    clean[c] = 0;
    val = atof(clean) * mult;
    if (val <= 0 || val > 2000000000.0) return 0;
    *out = (long)(val + 0.5);
    return 1;
}

/* Seberapa yakin token i adalah uang: 3 = ada Rp/rb/jt/titik ribuan, 2 = angka >= 100, 1 = angka kecil */
static int money_score(const Tokens *tk, int i, long v, int pakai_next) {
    const char *w = tk->t[i];
    size_t n = strlen(w);
    if (pakai_next || tolower((unsigned char)w[0]) == 'r') return 3;
    if (i > 0 && ieq(tk->t[i - 1], "rp")) return 3;
    if (strchr(w, '.') || (n > 0 && isalpha((unsigned char)w[n - 1]))) return 3;
    return v >= 100 ? 2 : 1;
}

/* Kalau nominal terpilih berupa "ribu" dan tepat sebelumnya ada "juta", keduanya dijumlahkan.
 * Return: indeks token pertama dari nominal gabungan. */
static int add_juta(Tokens *tk, int i, long *total) {
    const char *w = tk->t[i];
    size_t n = strlen(w);
    int ribu, pakai, mulai;
    long juta;
    ribu = (n > 1 && (ieq(w + n - 1, "k") || ieq(w + n - 2, "rb") || (n > 4 && ieq(w + n - 4, "ribu"))))
        || (i + 1 < tk->n && (ieq(tk->t[i + 1], "rb") || ieq(tk->t[i + 1], "ribu") || ieq(tk->t[i + 1], "k")));
    if (!ribu || *total >= 1000000 || i < 1 || tk->used[i - 1]) return i;
    if (ieq(tk->t[i - 1], "juta") || ieq(tk->t[i - 1], "jt")) mulai = i - 2;     /* "2 juta" */
    else mulai = i - 1;                                                          /* "2jt"    */
    if (mulai < 0 || tk->used[mulai]) return i;
    if (!parse_money(tk->t[mulai], mulai == i - 2 ? tk->t[i - 1] : NULL, &juta, &pakai)) return i;
    if (juta < 1000000 || juta % 100000 != 0 || (mulai == i - 2 && !pakai)) return i;
    for (int k = mulai; k < i; k++) tk->used[k] = 1;
    *total += juta;
    return mulai;
}

/* pilih yang paling meyakinkan; kalau seri, yang paling belakang. min_score 2 = abaikan angka kecil */
static int extract_money(Tokens *tk, long *out, int min_score) {
    int best = -1, best_score = min_score - 1, best_pakai = 0;
    for (int i = tk->n - 1; i >= 0; i--) {
        int pakai, score;
        long v;
        const char *next = (i + 1 < tk->n && !tk->used[i + 1]) ? tk->t[i + 1] : NULL;
        if (tk->used[i]) continue;
        if (!parse_money(tk->t[i], next, &v, &pakai)) continue;
        score = money_score(tk, i, v, pakai);
        if (score > best_score) { best = i; best_score = score; best_pakai = pakai; *out = v; }
    }
    if (best < 0) return 0;
    tk->used[best] = 1;
    if (best_pakai) tk->used[best + 1] = 1;
    best = add_juta(tk, best, out);                   /* "2 juta 500 ribu" */
    if (best > 0 && ieq(tk->t[best - 1], "rp")) tk->used[best - 1] = 1;   /* "rp 15000" */
    return 1;
}

/* ============================== perintah ================================= */
static void cmd_tugas(Tokens *tk, Result *r) {
    int date, rc, prio;
    char judul[LEN_TEXT], tgl[16], info[96];
    if (n_tugas >= MAX_ITEM) { res_set(r, 0, "Daftar tugas penuh (maks %d). Hapus beberapa dulu.", MAX_ITEM); return; }
    rc = extract_date(tk, 0, &date);
    if (rc < 0) { res_set(r, 0, "Tanggal deadline tidak dikenali. Contoh: deadline besok, deadline 16 des, deadline 16/12"); return; }
    prio = extract_priority(tk);
    if (!prio) prio = 2;                                          /* default: sedang */
    join_title(tk, judul, sizeof judul);
    if (!judul[0]) { res_set(r, 0, "Judul tugas kosong. Contoh: tugas laporan UAS deadline 16 des prioritas tinggi"); return; }

    for (int i = 0; i < n_tugas; i++)                 /* tolak tugas kembar yang belum selesai */
        if (!tugas[i].selesai && tugas[i].deadline == date && ieq(tugas[i].judul, judul)) {
            res_set(r, 0, "Tugas itu sudah ada (#%d \"%s\").", tugas[i].id, tugas[i].judul);
            return;
        }

    tugas[n_tugas].id = next_id_tugas();
    snprintf(tugas[n_tugas].judul, LEN_TEXT, "%s", judul);
    tugas[n_tugas].deadline = date;
    tugas[n_tugas].prioritas = prio;
    tugas[n_tugas].selesai = 0;
    n_tugas++;

    if (date) { fmt_date(date, tgl, sizeof tgl); rel_text(days_between(today_ymd(), date), info, sizeof info);
                res_set(r, 1, "Tugas #%d ditambahkan: \"%s\" - deadline %s (%s), prioritas %s.", tugas[n_tugas - 1].id, judul, tgl, info, NAMA_PRIO[prio]); }
    else        res_set(r, 1, "Tugas #%d ditambahkan: \"%s\" - tanpa deadline, prioritas %s.", tugas[n_tugas - 1].id, judul, NAMA_PRIO[prio]);
    simpan(r);
}

static void cmd_catat(Tokens *tk, Result *r) {
    int date;
    long nominal = 0;
    char ket[LEN_TEXT], rp[48], tgl[16];
    if (n_keluar >= MAX_ITEM) { res_set(r, 0, "Catatan pengeluaran penuh (maks %d).", MAX_ITEM); return; }
    int rc = extract_date(tk, 1, &date);                           /* urutan penting: tanggal dulu, baru nominal */
    if (rc < 0) { res_set(r, 0, "Tanggal tidak valid. Contoh: catat bensin 50.000 kemarin"); return; }
    if (rc == 0) date = today_ymd();
    if (!extract_money(tk, &nominal, 1)) { res_set(r, 0, "Nominal tidak ditemukan. Contoh: catat makan siang 25rb  /  catat bensin 50.000"); return; }
    join_title(tk, ket, sizeof ket);
    if (!ket[0]) snprintf(ket, sizeof ket, "Pengeluaran");

    keluar[n_keluar].id = next_id_keluar();
    snprintf(keluar[n_keluar].ket, LEN_TEXT, "%s", ket);
    keluar[n_keluar].nominal = nominal;
    keluar[n_keluar].tanggal = date;
    n_keluar++;

    fmt_rp(nominal, rp, sizeof rp);
    fmt_date(date, tgl, sizeof tgl);
    res_set(r, 1, "Tercatat #%d: %s - %s (%s).", keluar[n_keluar - 1].id, ket, rp, tgl);
    simpan(r);
}

/* "2 jam lagi" / "30 menit lagi" dihitung dari sekarang. Return 1 jika ketemu. */
static int extract_later(Tokens *tk, int *date, int *hhmm) {
    for (int i = 0; i + 2 < tk->n; i++) {
        long detik;
        time_t t;
        struct tm *lt;
        if (!is_number(tk->t[i]) || strlen(tk->t[i]) > 3 || !ieq(tk->t[i + 2], "lagi")) continue;
        if (ieq(tk->t[i + 1], "jam"))        detik = atol(tk->t[i]) * 3600L;
        else if (ieq(tk->t[i + 1], "menit")) detik = atol(tk->t[i]) * 60L;
        else continue;
        t = time(NULL) + detik;
        lt = localtime(&t);
        *date = ymd(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
        *hhmm = lt->tm_hour * 100 + lt->tm_min;
        tk->used[i] = tk->used[i + 1] = tk->used[i + 2] = 1;
        return 1;
    }
    return 0;
}

static void cmd_ingatkan(Tokens *tk, Result *r) {
    int date, jam = 0, ada_jam, ada_tgl, rc;
    char acara[LEN_TEXT], tgl[16], jm[8], note[64] = "";
    if (n_ingat >= MAX_ITEM) { res_set(r, 0, "Daftar pengingat penuh (maks %d).", MAX_ITEM); return; }
    if (extract_later(tk, &date, &jam)) {
        ada_jam = ada_tgl = 1;
    } else {
        ada_jam = extract_time(tk, &jam);
        if (ada_jam < 0) { res_set(r, 0, "Jam tidak valid. Contoh: jam 9, 09.00, jam 7 malam"); return; }
        rc = extract_date(tk, 0, &date);
        if (rc < 0) { res_set(r, 0, "Tanggal tidak dikenali. Contoh: ingatkan meeting besok 09.00"); return; }
        ada_tgl = (rc == 1);
    }
    join_title(tk, acara, sizeof acara);
    if (!acara[0]) { res_set(r, 0, "Acara kosong. Contoh: ingatkan meeting besok 09.00"); return; }
    if (!ada_jam) { jam = 800; snprintf(note, sizeof note, " (jam tidak disebut, diset 08:00)"); }
    if (!ada_tgl) date = (jam > now_hhmm()) ? today_ymd() : add_days(today_ymd(), 1);
    if (date < today_ymd() || (date == today_ymd() && jam < now_hhmm())) {
        res_set(r, 0, ada_jam ? "Waktu itu sudah lewat. Contoh: ingatkan meeting besok 09.00"
                              : "Jam 08:00 hari ini sudah lewat. Sebutkan jamnya, mis: ingatkan ujian hari ini jam 15");
        return;
    }

    ingat[n_ingat].id = next_id_ingat();
    snprintf(ingat[n_ingat].acara, LEN_TEXT, "%s", acara);
    ingat[n_ingat].tanggal = date;
    ingat[n_ingat].jam = jam;
    n_ingat++;

    fmt_date(date, tgl, sizeof tgl);
    fmt_time(jam, jm, sizeof jm);
    res_set(r, 1, "Pengingat #%d dibuat: \"%s\" pada %s pukul %s%s.", ingat[n_ingat - 1].id, acara, tgl, jm, note);
    simpan(r);
}

typedef struct {
    int aktif, terlambat, mendesak, selesai;
    long hari, bulan;
    int has_top, top_sisa, top_prio;  char top_judul[LEN_TEXT];
    int has_next, next_tgl, next_jam; char next_acara[LEN_TEXT];
} Rekap;

static void compute_rekap(Rekap *rk) {
    int today = today_ymd(), now = now_hhmm();
    memset(rk, 0, sizeof *rk);
    sort_tugas_by("deadline");
    insertion_sort(ingat, n_ingat, sizeof(Pengingat), cmp_ingat_waktu);
    for (int i = 0; i < n_tugas; i++) {
        if (tugas[i].selesai) { rk->selesai++; continue; }
        rk->aktif++;
        if (tugas[i].deadline) {
            int sisa = days_between(today, tugas[i].deadline);
            if (sisa < 0) rk->terlambat++;
            if (sisa <= 3) rk->mendesak++;
        }
        if (!rk->has_top) {                         /* tugas pertama setelah diurutkan = paling mendesak */
            rk->has_top = 1;
            snprintf(rk->top_judul, LEN_TEXT, "%s", tugas[i].judul);
            rk->top_sisa = tugas[i].deadline ? days_between(today, tugas[i].deadline) : 9999;
            rk->top_prio = tugas[i].prioritas;
        }
    }
    for (int i = 0; i < n_keluar; i++) {
        if (keluar[i].tanggal == today) rk->hari += keluar[i].nominal;
        if (keluar[i].tanggal / 100 == today / 100 && keluar[i].tanggal <= today) rk->bulan += keluar[i].nominal;
    }
    for (int i = 0; i < n_ingat; i++) {
        if (ingat[i].tanggal > today || (ingat[i].tanggal == today && ingat[i].jam >= now)) {
            rk->has_next = 1;
            rk->next_tgl = ingat[i].tanggal;
            rk->next_jam = ingat[i].jam;
            snprintf(rk->next_acara, LEN_TEXT, "%s", ingat[i].acara);
            break;
        }
    }
}

static void cmd_rekap(Result *r) {
    Rekap rk;
    char tgl[16], a[48], b[48], rel[48], jm[8];
    compute_rekap(&rk);
    fmt_date(today_ymd(), tgl, sizeof tgl);
    res_set(r, 1, "Rekap %s\n", tgl);
    res_add(r, "- Tugas aktif: %d (terlambat %d, mendesak <=3 hari %d), selesai %d\n", rk.aktif, rk.terlambat, rk.mendesak, rk.selesai);
    if (rk.has_top) {
        if (rk.top_sisa == 9999) snprintf(rel, sizeof rel, "tanpa deadline");
        else rel_text(rk.top_sisa, rel, sizeof rel);
        res_add(r, "- Paling mendesak: \"%s\" (%s, prioritas %s)\n", rk.top_judul, rel, NAMA_PRIO[rk.top_prio]);
    }
    fmt_rp(rk.hari, a, sizeof a);
    fmt_rp(rk.bulan, b, sizeof b);
    res_add(r, "- Pengeluaran: hari ini %s, bulan ini %s\n", a, b);
    if (rk.has_next) {
        fmt_date(rk.next_tgl, tgl, sizeof tgl);
        fmt_time(rk.next_jam, jm, sizeof jm);
        rel_text(days_between(today_ymd(), rk.next_tgl), rel, sizeof rel);
        res_add(r, "- Pengingat berikutnya: \"%s\" - %s %s (%s)", rk.next_acara, tgl, jm, rel);
    } else {
        res_add(r, "- Pengingat berikutnya: belum ada");
    }
}

static const char *skip_hash(const char *s) { return *s == '#' ? s + 1 : s; }   /* "#3" -> "3" */

static void cmd_selesai(Tokens *tk, Result *r) {
    int id, idx;
    if (tk->n < 2 || !is_number(skip_hash(tk->t[1]))) { res_set(r, 0, "Sebutkan nomor tugas. Contoh: selesai 3"); return; }
    id = atoi(skip_hash(tk->t[1]));
    idx = find_tugas(id);
    if (idx < 0) { res_set(r, 0, "Tugas #%d tidak ditemukan.", id); return; }
    tugas[idx].selesai = !tugas[idx].selesai;
    res_set(r, 1, tugas[idx].selesai ? "Tugas #%d \"%s\" ditandai selesai. Mantap!" : "Tugas #%d \"%s\" dibuka lagi.", id, tugas[idx].judul);
    simpan(r);
}

/* satu data terakhir yang dihapus disimpan di sini supaya bisa diurungkan */
static struct {
    int jenis;                  /* 0 kosong, 1 tugas, 2 pengeluaran, 3 pengingat */
    Tugas t;
    Pengeluaran k;
    Pengingat p;
} sampah;

static int hapus_item(const char *jenis, int id, Result *r) {
    int idx;
    if (ieq(jenis, "tugas") || ieq(jenis, "task")) {
        idx = find_tugas(id);
        if (idx < 0) { res_set(r, 0, "Tugas #%d tidak ditemukan.", id); return 0; }
        res_set(r, 1, "Tugas #%d \"%s\" dihapus.", id, tugas[idx].judul);
        sampah.jenis = 1; sampah.t = tugas[idx];
        memmove(&tugas[idx], &tugas[idx + 1], (size_t)(n_tugas - idx - 1) * sizeof(Tugas));
        n_tugas--;
    } else if (ieq(jenis, "catat") || ieq(jenis, "pengeluaran") || ieq(jenis, "keluar")) {
        idx = find_keluar(id);
        if (idx < 0) { res_set(r, 0, "Catatan #%d tidak ditemukan.", id); return 0; }
        res_set(r, 1, "Catatan #%d \"%s\" dihapus.", id, keluar[idx].ket);
        sampah.jenis = 2; sampah.k = keluar[idx];
        memmove(&keluar[idx], &keluar[idx + 1], (size_t)(n_keluar - idx - 1) * sizeof(Pengeluaran));
        n_keluar--;
    } else if (ieq(jenis, "ingat") || ieq(jenis, "ingatkan") || ieq(jenis, "pengingat")) {
        idx = find_ingat(id);
        if (idx < 0) { res_set(r, 0, "Pengingat #%d tidak ditemukan.", id); return 0; }
        res_set(r, 1, "Pengingat #%d \"%s\" dihapus.", id, ingat[idx].acara);
        sampah.jenis = 3; sampah.p = ingat[idx];
        memmove(&ingat[idx], &ingat[idx + 1], (size_t)(n_ingat - idx - 1) * sizeof(Pengingat));
        n_ingat--;
    } else {
        res_set(r, 0, "Jenis tidak dikenal. Pakai: hapus tugas 3 / hapus catat 2 / hapus ingat 1");
        return 0;
    }
    simpan(r);
    return r->ok;
}

static void cmd_hapus(Tokens *tk, Result *r) {
    if (tk->n < 3 || !is_number(skip_hash(tk->t[2]))) { res_set(r, 0, "Contoh: hapus tugas 3  /  hapus catat 2  /  hapus ingat 1"); return; }
    hapus_item(tk->t[1], atoi(skip_hash(tk->t[2])), r);
}

/* "batal": kembalikan data yang terakhir dihapus. Nomornya diganti kalau sudah terpakai. */
static void cmd_batal(Result *r) {
    if (sampah.jenis == 1 && n_tugas < MAX_ITEM) {
        if (find_tugas(sampah.t.id) >= 0) sampah.t.id = next_id_tugas();
        tugas[n_tugas++] = sampah.t;
        res_set(r, 1, "Tugas #%d \"%s\" dikembalikan.", sampah.t.id, sampah.t.judul);
    } else if (sampah.jenis == 2 && n_keluar < MAX_ITEM) {
        if (find_keluar(sampah.k.id) >= 0) sampah.k.id = next_id_keluar();
        keluar[n_keluar++] = sampah.k;
        res_set(r, 1, "Catatan #%d \"%s\" dikembalikan.", sampah.k.id, sampah.k.ket);
    } else if (sampah.jenis == 3 && n_ingat < MAX_ITEM) {
        if (find_ingat(sampah.p.id) >= 0) sampah.p.id = next_id_ingat();
        ingat[n_ingat++] = sampah.p;
        res_set(r, 1, "Pengingat #%d \"%s\" dikembalikan.", sampah.p.id, sampah.p.acara);
    } else {
        res_set(r, 0, sampah.jenis ? "Daftarnya penuh, tidak bisa dikembalikan." : "Tidak ada yang bisa dikembalikan.");
        return;
    }
    sampah.jenis = 0;
    simpan(r);
}

/* apakah "kata" ada di dalam "teks"? (huruf besar/kecil dianggap sama) */
static int contains_ci(const char *teks, const char *kata) {
    for (; *teks; teks++) {
        size_t i = 0;
        while (kata[i] && tolower((unsigned char)teks[i]) == tolower((unsigned char)kata[i])) i++;
        if (!kata[i]) return 1;
    }
    return 0;
}

#define MAKS_HASIL 8                              /* supaya pesan balasan tidak terpotong */

/* sequential search di ketiga array */
static void cmd_cari(Tokens *tk, Result *r) {
    char kata[LEN_TEXT], tgl[16], jm[8], rp[48];
    int n = 0;
    join_title(tk, kata, sizeof kata);
    if (!kata[0]) { res_set(r, 0, "Mau cari apa? Contoh: cari makan"); return; }
    res_set(r, 1, "Hasil cari \"%s\":", kata);
    for (int i = 0; i < n_tugas; i++) {
        if (!contains_ci(tugas[i].judul, kata)) continue;
        if (++n <= MAKS_HASIL) res_add(r, "\n- Tugas #%d: %s%s", tugas[i].id, tugas[i].judul, tugas[i].selesai ? " (selesai)" : "");
    }
    for (int i = 0; i < n_keluar; i++) {
        if (!contains_ci(keluar[i].ket, kata)) continue;
        fmt_rp(keluar[i].nominal, rp, sizeof rp);
        fmt_date(keluar[i].tanggal, tgl, sizeof tgl);
        if (++n <= MAKS_HASIL) res_add(r, "\n- Catat #%d: %s %s (%s)", keluar[i].id, keluar[i].ket, rp, tgl);
    }
    for (int i = 0; i < n_ingat; i++) {
        if (!contains_ci(ingat[i].acara, kata)) continue;
        fmt_date(ingat[i].tanggal, tgl, sizeof tgl);
        fmt_time(ingat[i].jam, jm, sizeof jm);
        if (++n <= MAKS_HASIL) res_add(r, "\n- Ingat #%d: %s (%s %s)", ingat[i].id, ingat[i].acara, tgl, jm);
    }
    if (n == 0) res_set(r, 0, "Tidak ada yang cocok dengan \"%s\".", kata);
    else if (n > MAKS_HASIL) res_add(r, "\n... dan %d lainnya. Pakai kata yang lebih spesifik.", n - MAKS_HASIL);
}

static const char *CONTOH_UBAH = "Contoh: ubah tugas 1 deadline lusa  /  ubah catat 2 30rb  /  ubah ingat 1 jam 10";

/* Tiga fungsi ubah_... : perubahan dikerjakan di salinan dulu, data asli baru ditimpa kalau
 * semuanya valid. Yang tidak disebut tetap seperti semula. Return 1 jika ada yang berubah. */
static int ubah_tugas(Tokens *tk, int id, Result *r) {
    const char *contoh = CONTOH_UBAH;
    char teks[LEN_TEXT], tgl[16];
    int idx, date = 0, rc;
    Tugas baru;
    int prio, hapus_dl = 0;
    idx = find_tugas(id);
    if (idx < 0) { res_set(r, 0, "Tugas #%d tidak ditemukan.", id); return 0; }
    baru = tugas[idx];
    for (int i = 3; i + 1 < tk->n; i++)
        if (ieq(tk->t[i], "tanpa") && ieq(tk->t[i + 1], "deadline")) { tk->used[i] = tk->used[i + 1] = 1; hapus_dl = 1; }
    rc = extract_date(tk, 0, &date);
    if (rc < 0) { res_set(r, 0, "Tanggal tidak dikenali. %s", contoh); return 0; }
    if (rc == 1) baru.deadline = date;
    if (hapus_dl) baru.deadline = 0;
    prio = extract_priority(tk);
    if (prio) baru.prioritas = prio;
    join_title(tk, teks, sizeof teks);
    if (ieq(teks, "prioritas") || ieq(teks, "prio") || strncmp(teks, "prioritas ", 10) == 0 || strncmp(teks, "prio ", 5) == 0) {
        res_set(r, 0, "Prioritas tidak dikenali. Pakai: tinggi, sedang, atau rendah."); return 0;
    }
    if (teks[0]) snprintf(baru.judul, LEN_TEXT, "%s", teks);
    if (!strcmp(baru.judul, tugas[idx].judul) && baru.deadline == tugas[idx].deadline && baru.prioritas == tugas[idx].prioritas) {
        res_set(r, 0, "Tidak ada yang diubah. %s", contoh); return 0;
    }
    for (int i = 0; i < n_tugas; i++)
        if (i != idx && !baru.selesai && !tugas[i].selesai && tugas[i].deadline == baru.deadline && ieq(tugas[i].judul, baru.judul)) {
            res_set(r, 0, "Tugas itu sudah ada (#%d).", tugas[i].id); return 0;
        }
    tugas[idx] = baru;
    if (baru.deadline) fmt_date(baru.deadline, tgl, sizeof tgl);
    res_set(r, 1, "Tugas #%d diubah: \"%s\" - %s%s, prioritas %s.", id, baru.judul,
            baru.deadline ? "deadline " : "tanpa deadline", baru.deadline ? tgl : "", NAMA_PRIO[baru.prioritas]);
    return 1;
}

static int ubah_catat(Tokens *tk, int id, Result *r) {
    const char *contoh = CONTOH_UBAH;
    char teks[LEN_TEXT], tgl[16], rp[48];
    int idx, date = 0, rc;
    Pengeluaran baru;
    long nominal = 0;
    idx = find_keluar(id);
    if (idx < 0) { res_set(r, 0, "Catatan #%d tidak ditemukan.", id); return 0; }
    baru = keluar[idx];
    rc = extract_date(tk, 1, &date);
    if (rc < 0) { res_set(r, 0, "Tanggal tidak valid. %s", contoh); return 0; }
    if (rc == 1) baru.tanggal = date;
    if (extract_money(tk, &nominal, 2)) baru.nominal = nominal;
    join_title(tk, teks, sizeof teks);
    if (teks[0]) snprintf(baru.ket, LEN_TEXT, "%s", teks);
    if (!strcmp(baru.ket, keluar[idx].ket) && baru.nominal == keluar[idx].nominal && baru.tanggal == keluar[idx].tanggal) {
        res_set(r, 0, "Tidak ada yang diubah. %s", contoh); return 0;
    }
    keluar[idx] = baru;
    fmt_rp(baru.nominal, rp, sizeof rp);
    fmt_date(baru.tanggal, tgl, sizeof tgl);
    res_set(r, 1, "Catatan #%d diubah: %s - %s (%s).", id, baru.ket, rp, tgl);
    return 1;
}

static int ubah_ingat(Tokens *tk, int id, Result *r) {
    const char *contoh = CONTOH_UBAH;
    char teks[LEN_TEXT], tgl[16], jm[8];
    int idx, date = 0, rc;
    Pengingat baru;
    int jam = 0, ada_jam = 0, ada_tgl = 0;
    idx = find_ingat(id);
    if (idx < 0) { res_set(r, 0, "Pengingat #%d tidak ditemukan.", id); return 0; }
    baru = ingat[idx];
    if (extract_later(tk, &date, &jam)) {
        ada_jam = ada_tgl = 1;
    } else {
        ada_jam = extract_time(tk, &jam);
        if (ada_jam < 0) { res_set(r, 0, "Jam tidak valid. %s", contoh); return 0; }
        rc = extract_date(tk, 0, &date);
        if (rc < 0) { res_set(r, 0, "Tanggal tidak dikenali. %s", contoh); return 0; }
        ada_tgl = (rc == 1);
    }
    if (ada_jam) baru.jam = jam;
    if (ada_tgl) baru.tanggal = date;
    if ((ada_jam || ada_tgl) && (baru.tanggal < today_ymd() || (baru.tanggal == today_ymd() && baru.jam < now_hhmm()))) {
        res_set(r, 0, "Waktu itu sudah lewat."); return 0;
    }
    join_title(tk, teks, sizeof teks);
    if (teks[0]) snprintf(baru.acara, LEN_TEXT, "%s", teks);
    if (!strcmp(baru.acara, ingat[idx].acara) && baru.tanggal == ingat[idx].tanggal && baru.jam == ingat[idx].jam) {
        res_set(r, 0, "Tidak ada yang diubah. %s", contoh); return 0;
    }
    ingat[idx] = baru;
    fmt_date(baru.tanggal, tgl, sizeof tgl);
    fmt_time(baru.jam, jm, sizeof jm);
    res_set(r, 1, "Pengingat #%d diubah: \"%s\" pada %s pukul %s.", id, baru.acara, tgl, jm);
    return 1;
}

static void cmd_ubah(Tokens *tk, Result *r) {
    const char *jenis;
    int id, berubah;

    if (tk->n < 4 || !is_number(skip_hash(tk->t[2]))) { res_set(r, 0, "%s", CONTOH_UBAH); return; }
    jenis = tk->t[1];
    id = atoi(skip_hash(tk->t[2]));
    tk->used[1] = tk->used[2] = 1;

    if (ieq(jenis, "tugas") || ieq(jenis, "task")) berubah = ubah_tugas(tk, id, r);
    else if (ieq(jenis, "catat") || ieq(jenis, "pengeluaran") || ieq(jenis, "keluar")) berubah = ubah_catat(tk, id, r);
    else if (ieq(jenis, "ingat") || ieq(jenis, "ingatkan") || ieq(jenis, "pengingat")) berubah = ubah_ingat(tk, id, r);
    else { res_set(r, 0, "Jenis tidak dikenal. %s", CONTOH_UBAH); return; }
    if (berubah) simpan(r);
}

static void cmd_bantuan(Result *r) {
    res_set(r, 1,
        "Perintah yang dikenali Asis:\n"
        "- tugas <judul> [deadline besok|16 des|16/12] [prioritas tinggi|sedang|rendah]\n"
        "- catat <keterangan> <nominal>   mis: catat makan siang 25rb\n"
        "- ingatkan <acara> [tanggal] [jam 09.00]   mis: ingatkan meeting jumat 09.00\n"
        "- ubah tugas|catat|ingat <no> <yang baru>   mis: ubah catat 2 30rb\n"
        "- cari <kata>   mis: cari makan\n"
        "- rekap  |  selesai <no>  |  hapus tugas|catat|ingat <no>  |  batal (urungkan hapus)");
}

static void handle_command(const char *line, Result *r) {
    Tokens tk;
    const char *c;
    if (strlen(line) > 400) { res_set(r, 0, "Perintah terlalu panjang (maks 400 karakter)."); return; }
    tokenize(&tk, line);
    if (tk.n == 0) { res_set(r, 0, "Ketik perintah dulu. Coba: bantuan"); return; }
    c = tk.t[0];
    tk.used[0] = 1;
    if (ieq(c, "tugas") || ieq(c, "task") || ieq(c, "todo")) cmd_tugas(&tk, r);
    else if (ieq(c, "catat") || ieq(c, "pengeluaran") || ieq(c, "keluar")) cmd_catat(&tk, r);
    else if (ieq(c, "ingatkan") || ieq(c, "ingat") || ieq(c, "reminder")) cmd_ingatkan(&tk, r);
    else if (ieq(c, "ubah") || ieq(c, "edit")) cmd_ubah(&tk, r);
    else if (ieq(c, "cari") || ieq(c, "search")) cmd_cari(&tk, r);
    else if (ieq(c, "rekap") || ieq(c, "ringkasan")) cmd_rekap(r);
    else if (ieq(c, "selesai") || ieq(c, "done")) cmd_selesai(&tk, r);
    else if (ieq(c, "hapus") || ieq(c, "delete")) cmd_hapus(&tk, r);
    else if (ieq(c, "batal") || ieq(c, "urungkan") || ieq(c, "undo")) cmd_batal(r);
    else if (ieq(c, "bantuan") || ieq(c, "help") || strcmp(c, "?") == 0) cmd_bantuan(r);
    else res_set(r, 0, "Perintah \"%s\" belum dikenali. Ketik \"bantuan\" untuk daftar perintah.", c);
}

/* ============================ buffer + JSON ============================== */
typedef struct { char *p; size_t len, cap; } Buf;

static void buf_init(Buf *b) { b->cap = 4096; b->len = 0; b->p = (char *)malloc(b->cap); if (b->p) b->p[0] = 0; }

static void buf_raw(Buf *b, const char *s, size_t n) {
    if (!b->p) return;
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap;
        char *np;
        while (b->len + n + 1 > nc) nc *= 2;
        np = (char *)realloc(b->p, nc);
        if (!np) return;
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}

static void buf_add(Buf *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) buf_raw(b, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}

static void buf_json_str(Buf *b, const char *s) {       /* tulis string JSON yang aman (escape) */
    buf_raw(b, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"')       buf_raw(b, "\\\"", 2);
        else if (c == '\\') buf_raw(b, "\\\\", 2);
        else if (c == '\n') buf_raw(b, "\\n", 2);
        else if (c < 32)    buf_raw(b, " ", 1);
        else                buf_raw(b, (const char *)&c, 1);
    }
    buf_raw(b, "\"", 1);
}

static void build_data_json(Buf *b, const char *sort_key) {
    Rekap rk;
    int today = today_ymd(), now = now_hhmm();
    char iso[16], jm[8];

    compute_rekap(&rk);                                   /* rekap memakai urutan bawaan */
    sort_tugas_by(sort_key);                              /* lalu daftar diurutkan sesuai pilihan user */
    insertion_sort(keluar, n_keluar, sizeof(Pengeluaran), cmp_keluar_terbaru);

    fmt_iso(today, iso, sizeof iso);
    buf_add(b, "{\"hari_ini\":\"%s\",\"jam\":%d,\"sort\":", iso, now);
    buf_json_str(b, sort_key && *sort_key ? sort_key : "deadline");
    buf_add(b, ",\"rekap\":{\"aktif\":%d,\"terlambat\":%d,\"mendesak\":%d,\"selesai\":%d,\"hari\":%ld,\"bulan\":%ld}",
            rk.aktif, rk.terlambat, rk.mendesak, rk.selesai, rk.hari, rk.bulan);

    buf_add(b, ",\"tugas\":[");
    for (int i = 0; i < n_tugas; i++) {
        buf_add(b, "%s{\"id\":%d,\"judul\":", i ? "," : "", tugas[i].id);
        buf_json_str(b, tugas[i].judul);
        if (tugas[i].deadline) {
            fmt_iso(tugas[i].deadline, iso, sizeof iso);
            buf_add(b, ",\"deadline\":\"%s\",\"sisa\":%d", iso, days_between(today, tugas[i].deadline));
        } else buf_add(b, ",\"deadline\":\"\",\"sisa\":null");
        buf_add(b, ",\"prioritas\":%d,\"selesai\":%s}", tugas[i].prioritas, tugas[i].selesai ? "true" : "false");
    }
    buf_add(b, "],\"pengeluaran\":[");
    for (int i = 0; i < n_keluar; i++) {
        buf_add(b, "%s{\"id\":%d,\"ket\":", i ? "," : "", keluar[i].id);
        buf_json_str(b, keluar[i].ket);
        fmt_iso(keluar[i].tanggal, iso, sizeof iso);
        buf_add(b, ",\"nominal\":%ld,\"tanggal\":\"%s\"}", keluar[i].nominal, iso);
    }
    buf_add(b, "],\"pengingat\":[");
    for (int i = 0; i < n_ingat; i++) {
        int lewat = ingat[i].tanggal < today || (ingat[i].tanggal == today && ingat[i].jam < now);
        buf_add(b, "%s{\"id\":%d,\"acara\":", i ? "," : "", ingat[i].id);
        buf_json_str(b, ingat[i].acara);
        fmt_iso(ingat[i].tanggal, iso, sizeof iso);
        fmt_time(ingat[i].jam, jm, sizeof jm);
        buf_add(b, ",\"tanggal\":\"%s\",\"jam\":\"%s\",\"sisa\":%d,\"lewat\":%s}",
                iso, jm, days_between(today, ingat[i].tanggal), lewat ? "true" : "false");
    }
    buf_add(b, "]}");
}

static void build_result_json(Buf *b, const Result *r) {
    buf_add(b, "{\"ok\":%s,\"pesan\":", r->ok ? "true" : "false");
    buf_json_str(b, r->msg);
    buf_add(b, "}");
}

/* ================================ HTTP =================================== */
static int wait_readable(SOCKET s, int ms) {
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(s, &fds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select((int)s + 1, &fds, NULL, NULL, &tv);
}

static void send_all(SOCKET c, const char *data, size_t len) {
    while (len > 0) {
        int n = send(c, data, (int)len, 0);
        if (n <= 0) return;
        data += n;
        len -= (size_t)n;
    }
}

static void send_response(SOCKET c, int code, const char *status, const char *ctype, const char *body, size_t len) {
    char hdr[300];
    int n = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, status, ctype, (unsigned long)len);
    send_all(c, hdr, (size_t)n);
    if (len) send_all(c, body, len);
}

static void send_text(SOCKET c, int code, const char *status, const char *text) {
    send_response(c, code, status, "text/plain; charset=utf-8", text, strlen(text));
}

static const char *mime_of(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (ieq(dot, ".html")) return "text/html; charset=utf-8";
    if (ieq(dot, ".css"))  return "text/css; charset=utf-8";
    if (ieq(dot, ".js"))   return "application/javascript; charset=utf-8";
    if (ieq(dot, ".svg"))  return "image/svg+xml";
    if (ieq(dot, ".png"))  return "image/png";
    if (ieq(dot, ".ico"))  return "image/x-icon";
    if (ieq(dot, ".json")) return "application/json; charset=utf-8";
    return "application/octet-stream";
}

static void serve_static(SOCKET c, const char *url_path) {
    char file[300];
    FILE *f;
    long size;
    char *data;
    if (strcmp(url_path, "/") == 0) url_path = "/index.html";
    if (strstr(url_path, "..") || strchr(url_path, '\\') || strlen(url_path) > 200) { send_text(c, 400, "Bad Request", "Bad Request"); return; }
    for (const char *p = url_path; *p; p++)
        if (!(isalnum((unsigned char)*p) || *p == '/' || *p == '.' || *p == '_' || *p == '-')) { send_text(c, 400, "Bad Request", "Bad Request"); return; }
    snprintf(file, sizeof file, "public%s", url_path);
    f = fopen(file, "rb");
    if (!f) { send_text(c, 404, "Not Found", "404 - File tidak ditemukan"); return; }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (char *)malloc((size_t)size + 1);
    if (!data) { fclose(f); send_text(c, 500, "Internal Server Error", "Memori habis"); return; }
    size = (long)fread(data, 1, (size_t)size, f);
    fclose(f);
    send_response(c, 200, "OK", mime_of(file), data, (size_t)size);
    free(data);
}

static int header_int(const char *req, const char *name) {           /* baca nilai header angka */
    size_t nl = strlen(name);
    for (const char *p = req; p && *p; p = strstr(p, "\r\n") ? strstr(p, "\r\n") + 2 : NULL) {
        size_t i;
        for (i = 0; i < nl; i++) if (tolower((unsigned char)p[i]) != tolower((unsigned char)name[i])) break;
        if (i == nl && p[nl] == ':') return atoi(p + nl + 1);
        if (p[0] == '\r') break;
    }
    return -1;
}

static int query_value(const char *query, const char *key, char *out, size_t cap) {
    size_t kl = strlen(key);
    const char *p = query;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            size_t n = strcspn(p + kl + 1, "&");
            if (n >= cap) n = cap - 1;
            memcpy(out, p + kl + 1, n);
            out[n] = 0;
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}

static void handle_client(SOCKET c) {
    char req[REQ_MAX + 1], method[8] = "", target[512] = "", query[256] = "", val[64];
    int total = 0, hdr_end = -1, clen;
    char *body, *q;
    Buf out;
    Result r;

    while (total < REQ_MAX) {                              /* baca header */
        int n;
        char *e;
        if (wait_readable(c, 700) <= 0) break;
        n = recv(c, req + total, REQ_MAX - total, 0);
        if (n <= 0) break;
        total += n;
        req[total] = 0;
        e = strstr(req, "\r\n\r\n");
        if (e) { hdr_end = (int)(e - req) + 4; break; }
    }
    if (hdr_end < 0) return;                               /* koneksi kosong (preconnect browser) */

    clen = header_int(req, "Content-Length");
    if (clen < 0) clen = 0;
    if (hdr_end + clen > REQ_MAX) { send_text(c, 413, "Payload Too Large", "Terlalu besar"); return; }
    while (total - hdr_end < clen) {                       /* baca body */
        int n;
        if (wait_readable(c, 700) <= 0) break;
        n = recv(c, req + total, REQ_MAX - total, 0);
        if (n <= 0) break;
        total += n;
    }
    req[total] = 0;
    body = req + hdr_end;
    if (total - hdr_end >= clen) body[clen] = 0;

    if (sscanf(req, "%7s %511s", method, target) != 2) { send_text(c, 400, "Bad Request", "Bad Request"); return; }
    q = strchr(target, '?');
    if (q) { *q = 0; snprintf(query, sizeof query, "%.255s", q + 1); }

    if (strncmp(target, "/api/", 5) != 0 && strcmp(target, "/favicon.ico") != 0) { /* log singkat untuk halaman */
        printf("%s %s\n", method, target);
    }

    if (strcmp(method, "GET") == 0 && strcmp(target, "/api/data") == 0) {
        char key[24] = "deadline";
        query_value(query, "sort", key, sizeof key);
        buf_init(&out);
        build_data_json(&out, key);
        send_response(c, 200, "OK", "application/json; charset=utf-8", out.p, out.len);
        free(out.p);
    } else if (strcmp(method, "POST") == 0 && strcmp(target, "/api/cmd") == 0) {
        printf("  > %s\n", body);
        handle_command(body, &r);
        buf_init(&out);
        build_result_json(&out, &r);
        send_response(c, 200, "OK", "application/json; charset=utf-8", out.p, out.len);
        free(out.p);
    } else if (strcmp(method, "POST") == 0 && strcmp(target, "/api/selesai") == 0) {
        Tokens tk;
        char line[96];
        if (!query_value(query, "id", val, sizeof val)) snprintf(val, sizeof val, "0");
        snprintf(line, sizeof line, "selesai %s", val);
        tokenize(&tk, line);
        cmd_selesai(&tk, &r);
        buf_init(&out);
        build_result_json(&out, &r);
        send_response(c, 200, "OK", "application/json; charset=utf-8", out.p, out.len);
        free(out.p);
    } else if (strcmp(method, "POST") == 0 && strcmp(target, "/api/hapus") == 0) {
        char jenis[24] = "";
        query_value(query, "jenis", jenis, sizeof jenis);
        if (!query_value(query, "id", val, sizeof val)) snprintf(val, sizeof val, "0");
        hapus_item(jenis, atoi(val), &r);
        buf_init(&out);
        build_result_json(&out, &r);
        send_response(c, 200, "OK", "application/json; charset=utf-8", out.p, out.len);
        free(out.p);
    } else if (strcmp(method, "GET") == 0 && strcmp(target, "/favicon.ico") == 0) {
        send_response(c, 204, "No Content", "text/plain", "", 0);
    } else if (strcmp(method, "GET") == 0) {
        serve_static(c, target);
    } else {
        send_text(c, 405, "Method Not Allowed", "Method tidak didukung");
    }
}

/* ================================= main ================================== */
int main(int argc, char **argv) {
    int port = DEFAULT_PORT, lan = 0;
    SOCKET srv;
    struct sockaddr_in addr;

    for (int i = 1; i < argc; i++) {             /* asis [port] [lan] */
        if (ieq(argv[i], "lan")) lan = 1;
        else if (atoi(argv[i]) > 0) port = atoi(argv[i]);
    }

#ifdef _WIN32
    { WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w) != 0) { printf("Gagal memulai Winsock\n"); return 1; } }
#endif
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);      /* browser sering menutup koneksi duluan; jangan sampai server ikut mati */
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    MKDIR("data");
    load_all();

    srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv == INVALID_SOCKET) { printf("Gagal membuat socket\n"); return 1; }
#ifndef _WIN32
    { int opt = 1; setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof opt); }
#endif
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    /* bawaan: hanya komputer ini. "lan" = boleh dibuka dari HP di Wi-Fi yang sama (tanpa login!) */
    addr.sin_addr.s_addr = htonl(lan ? INADDR_ANY : INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) != 0) {
        printf("Gagal bind port %d (mungkin sedang dipakai). Coba: asis.exe 9000\n", port);
        return 1;
    }
    if (listen(srv, 16) != 0) { printf("Gagal listen\n"); return 1; }

    printf("=====================================\n");
    printf("  ASIS berjalan!  Buka di browser:\n");
    printf("  http://localhost:%d\n", port);
    printf("  (Ctrl+C untuk berhenti)\n");
    if (lan) printf("  Mode LAN: siapa pun di Wi-Fi ini bisa membuka datamu.\n");
    printf("=====================================\n");
    printf("Data dimuat: %d tugas, %d pengeluaran, %d pengingat\n", n_tugas, n_keluar, n_ingat);

    for (;;) {
        struct sockaddr_in ca;
        socklen_compat cl = (socklen_compat)sizeof ca;
        SOCKET c = accept(srv, (struct sockaddr *)&ca, &cl);
        if (c == INVALID_SOCKET) continue;
        handle_client(c);
        CLOSESOCK(c);
    }
    return 0;
}
