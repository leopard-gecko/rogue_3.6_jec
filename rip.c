/*
 * File for the fun ends
 * Death or a total win
 *
 * @(#)rip.c	3.13 (Berkeley) 6/16/81
 *
 * CHANGE!  Mike Hibler @ New Mexico Tech
 *	Added constant NUMTOP which is the number of top scores to keep.
 *	NUMTOP is defined in mach_dep.h.
 */

/* _XOPEN_SOURCE=600 hides flock() and LOCK_* in the macOS SDK.
 * Enable Darwin extensions for this translation unit only. */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif

#include <curses.h>
#include <time.h>
#include <signal.h>
#include <ctype.h>
#include <sys/types.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <stdint.h>
#else
#include <pwd.h>
#endif
#include "mach_dep.h"
#include "rogue.h"
extern char encstr[];

/* The score file itself is the lock target; do not create .lock files.
 * Keep the lock only while reading and writing the score data. */
#define ROGUE_SCORE_LOCK_RETRIES 50  /* 50 * 100 ms = five seconds */

#ifdef _WIN32
static HANDLE rogue_score_lock_handle = INVALID_HANDLE_VALUE;
static OVERLAPPED rogue_score_lock_overlapped;

static int rogue_score_lock_acquire(FILE *outf)
{
    intptr_t os_handle;
    HANDLE handle;
    DWORD error;
    int attempt;

    if (outf == NULL || _fileno(outf) < 0)
        return FALSE;
    os_handle = _get_osfhandle(_fileno(outf));
    if (os_handle == -1)
        return FALSE;
    handle = (HANDLE)os_handle;
    memset(&rogue_score_lock_overlapped, 0,
           sizeof rogue_score_lock_overlapped);
    for (attempt = 0; attempt <= ROGUE_SCORE_LOCK_RETRIES; attempt++)
    {
        if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK |
                      LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0,
                      &rogue_score_lock_overlapped))
        {
            rogue_score_lock_handle = handle;
            return TRUE;
        }
        error = GetLastError();
        if (error != ERROR_LOCK_VIOLATION && error != ERROR_IO_PENDING)
        {
            errno = EIO;
            return FALSE;
        }
        if (attempt < ROGUE_SCORE_LOCK_RETRIES)
            Sleep(100);
    }
    errno = EWOULDBLOCK;
    return FALSE;
}

static void rogue_score_lock_release(FILE *outf)
{
    (void)outf;
    if (rogue_score_lock_handle != INVALID_HANDLE_VALUE)
    {
        (void)UnlockFileEx(rogue_score_lock_handle, 0, 1, 0,
                           &rogue_score_lock_overlapped);
        /* The FILE* owns this handle; do not close it here. */
        rogue_score_lock_handle = INVALID_HANDLE_VALUE;
    }
}
#else
#include <sys/file.h>
#include <sys/select.h>
#include <sys/time.h>

static int rogue_score_lock_acquire(FILE *outf)
{
    int fd, attempt, error;

    if (outf == NULL || (fd = fileno(outf)) < 0)
        return FALSE;
    for (attempt = 0; attempt <= ROGUE_SCORE_LOCK_RETRIES; attempt++)
    {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0)
            return TRUE;
        error = errno;
        if (error != EWOULDBLOCK && error != EAGAIN && error != EINTR)
        {
            errno = error;
            return FALSE;
        }
        if (attempt < ROGUE_SCORE_LOCK_RETRIES)
        {
            struct timeval wait = { 0, 100000 };
            (void)select(0, NULL, NULL, NULL, &wait);
        }
    }
    errno = EWOULDBLOCK;
    return FALSE;
}

static void rogue_score_lock_release(FILE *outf)
{
    if (outf != NULL)
        (void)flock(fileno(outf), LOCK_UN);
}
#endif /* _WIN32 */

/* Berkeley kept ten scores.  Accept the old 20-entry JEC file only to
 * preserve its complete contents before shortening it to ten entries.  The
 * record layout and original XOR encoding are deliberately unchanged. */
#define ROGUE_SCORE_OLD_TOP 20
struct sc_ent {
    int sc_score;
    char sc_name[80];
    int sc_flags;
    int sc_level;
    int sc_uid;
    char sc_monster;
};

static int rogue_score_sync(int fd)
{
#ifdef _WIN32
    return _commit(fd) == 0;
#else
    return fsync(fd) == 0;
#endif
}

static int rogue_score_resize(int fd, unsigned long size)
{
#ifdef _WIN32
    return _chsize_s(fd, size) == 0;
#else
    return ftruncate(fd, (off_t)size) == 0;
#endif
}

static void rogue_score_error(const char *detail)
{
    fprintf(stderr, "%s: %s\n",
            JSTR("スコアファイルを安全に処理できませんでした",
                 "Cannot safely process score file"), detail);
}

/* Check file length *before* decoding.  encread() decodes beyond a short
 * read, so never call it on an unvalidated score file. */
static int rogue_score_load(FILE *in, struct sc_ent scores[NUMTOP],
                            unsigned char old_raw[ROGUE_SCORE_OLD_TOP *
                                                  sizeof(struct sc_ent)],
                            int *old_format)
{
    long length;
    size_t i, n, count;
    int previous = 0;
    char *key;
    struct sc_ent decoded[ROGUE_SCORE_OLD_TOP];
    unsigned char *plain = (unsigned char *)decoded;

    *old_format = FALSE;
    memset(scores, 0, NUMTOP * sizeof(*scores));
    if (fseek(in, 0L, SEEK_END) != 0 || (length = ftell(in)) < 0 ||
        fseek(in, 0L, SEEK_SET) != 0)
        return FALSE;
    if (length == 0)
        return TRUE;
    if (length == (long)(NUMTOP * sizeof(struct sc_ent)))
        count = NUMTOP;
    else if (length == (long)(ROGUE_SCORE_OLD_TOP * sizeof(struct sc_ent)))
        count = ROGUE_SCORE_OLD_TOP;
    else
        return FALSE;

    n = count * sizeof(struct sc_ent);
    if (fread(old_raw, 1, n, in) != n || ferror(in))
        return FALSE;
    memcpy(decoded, old_raw, n);
    key = encstr;
    for (i = 0; i < n; i++)
    {
        plain[i] ^= (unsigned char)*key++;
        if (*key == '\0')
            key = encstr;
    }
    /* No padding or names may be trusted until the complete scoreboard is
     * validated.  Empty entries have historically arbitrary filler bytes. */
    for (i = 0; i < count; i++)
    {
        struct sc_ent *entry = &decoded[i];
        if (entry->sc_score < 0 ||
            (entry->sc_score != 0 &&
             (memchr(entry->sc_name, '\0', sizeof entry->sc_name) == NULL ||
              entry->sc_flags < 0 || entry->sc_flags > 2 ||
              (entry->sc_flags == 0 &&
               !((entry->sc_monster >= 'A' && entry->sc_monster <= 'Z') ||
                 entry->sc_monster == 'a' || entry->sc_monster == 'b' ||
                 entry->sc_monster == 'd')))))
            return FALSE;
        if (i != 0 && entry->sc_score > previous)
            return FALSE;
        previous = entry->sc_score;
    }
    memcpy(scores, decoded, NUMTOP * sizeof(*scores));
    *old_format = count == ROGUE_SCORE_OLD_TOP;
    return TRUE;
}

/* On Unix, persist the newly created backup's directory entry before the
 * old score file is truncated.  File fsync alone does not ensure the name
 * survives a sudden power loss. */
static int rogue_score_sync_backup_directory(const char *backup)
{
#ifdef _WIN32
    (void)backup;
    return TRUE; /* _commit covers file data; Windows manages directory metadata. */
#else
    char dirname[1100];
    const char *slash = strrchr(backup, '/');
    size_t length = slash == NULL ? 0 : (size_t)(slash - backup);
    int dirfd, ok;
    if (length >= sizeof dirname)
        return FALSE;
    if (slash == NULL)
        strcpy(dirname, ".");
    else if (length == 0)
        strcpy(dirname, "/");
    else
    {
        memcpy(dirname, backup, length);
        dirname[length] = '\0';
    }
    dirfd = open(dirname, O_RDONLY
#ifdef O_DIRECTORY
                 | O_DIRECTORY
#endif
                 );
    if (dirfd < 0)
        return FALSE;
    ok = fsync(dirfd) == 0;
    if (close(dirfd) != 0)
        ok = FALSE;
    return ok;
#endif
}

/* Copy the original encrypted 20-entry file to a new, never-overwritten name
 * in the same directory.  It contains *all* 20 records for rollback. */
static int rogue_score_backup(const char *score_path, const unsigned char *raw,
                              size_t length, char *backup, size_t backup_size)
{
    int fd = -1, attempt, wrote, ok;
    FILE *verify;
    unsigned char check[ROGUE_SCORE_OLD_TOP * sizeof(struct sc_ent)];
    size_t done;
    for (attempt = 0; attempt < 1000; attempt++)
    {
        int n = (attempt == 0)
            ? snprintf(backup, backup_size, "%s.bak20", score_path)
            : snprintf(backup, backup_size, "%s.bak20.%d", score_path,
                       attempt);
        if (n < 0 || (size_t)n >= backup_size)
            return FALSE;
#ifdef _WIN32
        {
            wchar_t *wide = rogue_windows_utf8_to_wide(backup);
            if (wide == NULL)
                return FALSE;
            fd = _wopen(wide, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0600);
            free(wide);
        }
#else
        fd = open(backup, O_WRONLY | O_CREAT | O_EXCL, 0600);
#endif
        if (fd >= 0)
            break;
        if (errno != EEXIST)
            return FALSE;
    }
    if (fd < 0)
        return FALSE;
    done = 0;
    ok = TRUE;
    while (done < length)
    {
#ifdef _WIN32
        wrote = _write(fd, raw + done, (unsigned int)(length - done));
#else
        wrote = (int)write(fd, raw + done, length - done);
#endif
        if (wrote <= 0)
        {
            ok = FALSE;
            break;
        }
        done += (size_t)wrote;
    }
    if (ok)
        ok = rogue_score_sync(fd);
    if (close(fd) != 0)
        ok = FALSE;
    if (ok)
    {
#ifdef _WIN32
        verify = rogue_windows_fopen_utf8(backup, "rb");
#else
        verify = fopen(backup, "rb");
#endif
        if (verify == NULL)
            ok = FALSE;
        else
        {
            ok = fread(check, 1, length, verify) == length &&
                 fgetc(verify) == EOF && memcmp(raw, check, length) == 0;
            if (fclose(verify) != 0)
                ok = FALSE;
        }
    }
    if (ok)
        ok = rogue_score_sync_backup_directory(backup);
    if (!ok)
    {
#ifdef _WIN32
        (void)rogue_windows_unlink_utf8(backup);
#else
        (void)unlink(backup);
#endif
    }
    return ok;
}

/* Shrink the *locked inode*, not an unprotected replacement pathname.  A
 * fully synced and verified backup must exist before this call. */
static int rogue_score_migrate(FILE *outf, const char *score_path,
                               const unsigned char *old_raw)
{
    char backup[1100];
    int fd = fileno(outf);
    unsigned long new_size = (unsigned long)(NUMTOP * sizeof(struct sc_ent));
    unsigned long old_size = (unsigned long)(ROGUE_SCORE_OLD_TOP * sizeof(struct sc_ent));
    int good;
    if (!rogue_score_backup(score_path, old_raw, old_size,
                            backup, sizeof backup))
    {
        rogue_score_error(JSTR("旧20件ファイルのバックアップに失敗しました。",
                                "Cannot back up original 20-entry scores."));
        return FALSE;
    }
    good = fflush(outf) == 0 && rogue_score_resize(fd, new_size) &&
           rogue_score_sync(fd) && fseek(outf, 0L, SEEK_END) == 0 &&
           ftell(outf) == (long)new_size;
    if (!good)
    {
        /* Best-effort rollback; the independent backup is never touched. */
        if (fseek(outf, 0L, SEEK_SET) == 0 &&
            fwrite(old_raw, 1, old_size, outf) == old_size &&
            fflush(outf) == 0 && rogue_score_resize(fd, old_size))
            (void)rogue_score_sync(fd);
        rogue_score_error(JSTR("旧スコアの移行に失敗しました。バックアップを確認してください。",
                                "Score migration failed; retain the backup."));
        return FALSE;
    }
    return fseek(outf, 0L, SEEK_SET) == 0;
}

/* Score writes are always complete 10-record files, with the same original
 * encryption and a flush+truncate+sync before releasing the lock. */
static int rogue_score_commit(FILE *outf, char *data, unsigned int size)
{
    int ok = fseek(outf, 0L, SEEK_SET) == 0;
    if (ok)
    {
        encwrite(data, size, outf);
        ok = !ferror(outf) && fflush(outf) == 0;
    }
    if (ok)
        ok = rogue_score_resize(fileno(outf), size) &&
             rogue_score_sync(fileno(outf));
    if (!ok)
        rogue_score_error(JSTR("スコアを書き込めませんでした。",
                                "Could not save the score."));
    return ok;
}


static char *rip[] = {
"                       __________",
"                      /          \\",
JSTR_STATIC("                     /            \\", "                     /    REST    \\"),
JSTR_STATIC("                    /              \\", "                    /      IN      \\"),
JSTR_STATIC("                   /                \\", "                   /     PEACE      \\"),
"                  /                  \\",
"                  |                  |",
"                  |                  |",
JSTR_STATIC("                  |                  |", "                  |   killed by a    |"),
"                  |                  |",
"                  |       1980       |",
"                 *|     *  *  *      | *",
"         ________)/\\\\_//(\\/(/\\)/\\//\\/|_)_______",
    0
};
void
jrogue_apply_rip_language(void)
{
    rip[2] = (char *) JSTR("                     /            \\", "                     /    REST    \\");
    rip[3] = (char *) JSTR("                    /              \\", "                    /      IN      \\");
    rip[4] = (char *) JSTR("                   /                \\", "                   /     PEACE      \\");
    rip[8] = (char *) JSTR("                  |                  |", "                  |   killed by a    |");
}

static void
grave_bounds(int row, int *left, int *right)
{
    switch (row)
    {
	case 9:  *left = 23; *right = 32; break;
	case 10: *left = 22; *right = 33; break;
	case 11: *left = 21; *right = 34; break;
	case 12: *left = 20; *right = 35; break;
	case 13: *left = 19; *right = 36; break;
	default: *left = 19; *right = 36; break;
    }
}

static void
grave_text(int row, const char *text)
{
    int left, right, width, col, i;

    grave_bounds(row, &left, &right);
    width = right - left + 1;
    /* Match Berkeley 3.6's tombstone centering even when text overflows
     * the stone: ASCII uses the original column calculation; Japanese
     * uses terminal display cells instead of UTF-8 bytes. */
    col = 28 - ((rogue_display_width(text) + 1) / 2);
    move(row, left);
    for (i = 0; i < width; i++)
	addch(' ');
    move(row, col);
    rogue_waddstr_utf8(stdscr, text);
}


/*
 * death:
 *	Do something really fun when he dies
 */

void death(char monst)
{
    register char **dp = rip;
    register char *killer;
    register struct tm *lt;
    time_t date;
    char buf[80];

    time(&date);
    lt = localtime(&date);
    rogue_vt_clear_window(stdscr);
    clear();
    move(8, 0);
    while (*dp)
	printw("%s\n", *dp++);
    if (jrogue_lang_is_japanese)
    {
	grave_text(11, "安らかに");
	grave_text(12, "眠れ");
    }
    grave_text(14, whoami);
    purse -= purse/10;
    sprintf(buf, JSTR("＄%d", "%d Au"), purse);
    grave_text(15, buf);
    killer = killname(monst);
    if (jrogue_lang_is_japanese)
    {
	grave_text(16, killer);
	grave_text(17, isupper(monst) ? "と戦いて死す" : "により死す");
    }
    else
    {
	grave_text(17, killer);
	mvaddstr(16, 33, vowelstr(killer));
    }
    /* tm_year is years since 1900.  The original code wrote only
     * the last two digits into the tombstone's built-in "1980" text.
     * On modern systems tm_year is now 100 or greater, which produced
     * broken years such as "19126".  Write the full year instead.
     */
    sprintf(prbuf, "%4d", 1900 + lt->tm_year);
    mvaddstr(18, 26, prbuf);
    move(ROGUE_SCREEN_LINES-1, 0);
    addstr(JSTR("［リターンを押してください］", "[Press return to continue]"));
    draw(stdscr);
    wait_for_window(stdscr, '\n');
    score(purse, 0, monst);
    exit(0);
}

/*
 * The score list is printed after endwin(), on the normal terminal screen.
 * Clear remnants of earlier output before a game-over score display, but
 * leave a standalone "rogue -s" listing and redirected stdout untouched.
 * Windows keeps its existing direct-launch-only console clearing behavior.
 */
static void
score_clear_plain_screen(int flags)
{
    if (flags == -1)
        return;
#ifdef _WIN32
    rogue_windows_clear_score_screen();
#else
    if (isatty(fileno(stdout)))
    {
        fputs("\033[0m\033[H\033[2J", stdout);
        fflush(stdout);
    }
#endif
}

/*
 * score -- figure score and post it.
 */

/* VARARGS2 */
void score(int amount, int flags, char monst)
{
    struct sc_ent top_ten[NUMTOP];
    register struct sc_ent *scp;
    register int i;
    register struct sc_ent *sc2;
    register FILE *outf = NULL;
    register char *killer;
    register int prflags = 0;
    register int fd;
    char score_path[1024];
    struct sc_ent deleted[NUMTOP];
    unsigned char old_raw[ROGUE_SCORE_OLD_TOP * sizeof(struct sc_ent)];
    int deleted_count = 0;
    int old_format = FALSE;
    int readonly = flags == -1;
    static char *reason[] = {
	"killed",
	"quit",
	"A total winner",
    };
    if (flags != -1)
	rogue_endwin();
    /* The original wizard prompt may wait for interactive input.  Get it
     * before acquiring the lock, so other players can still post scores. */
    signal(SIGINT, SIG_DFL);
    if (wizard && flags != -1 && flags != 0)
    {
        printf("%s", JSTR("［リターンを押してください］", "[Press return to continue]"));
        fflush(stdout);
        fgets(prbuf, sizeof prbuf, stdin);
        prbuf[strcspn(prbuf, "\n")] = '\0';
    }
    else
        prbuf[0] = '\0';
    if (wizard)
    {
        if (strcmp(prbuf, "names") == 0)
            prflags = 1;
        else if (strcmp(prbuf, "edit") == 0)
            prflags = 2;
    }

    /* A standalone -s is read-only: no creation, migration, or rewrites. */
    rogue_build_file_path(score_path, sizeof score_path, SCOREDIR, SCOREFILE);
    memset(top_ten, 0, sizeof top_ten);
#ifdef _WIN32
    {
        wchar_t *wide_score_path = rogue_windows_utf8_to_wide(score_path);
        if (wide_score_path == NULL)
            return;
        if (readonly)
            fd = _wopen(wide_score_path, O_RDONLY | O_BINARY, 0600);
        else
        {
            fd = _wopen(wide_score_path,
                        O_RDWR | O_CREAT | O_EXCL | O_BINARY, 0600);
            if (fd < 0 && errno == EEXIST)
                fd = _wopen(wide_score_path, O_RDWR | O_BINARY, 0600);
        }
        free(wide_score_path);
    }
#else
    if (readonly)
        fd = open(score_path, O_RDONLY);
    else
    {
        fd = open(score_path, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd < 0 && errno == EEXIST)
            fd = open(score_path, O_RDWR);
    }
#endif
    if (fd < 0)
    {
        if (readonly && errno == ENOENT)
            goto display_scores;
        rogue_score_error(JSTR("スコアファイルを開けませんでした。",
                                "Could not open score file."));
        return;
    }
#ifdef _WIN32
    outf = _fdopen(fd, readonly ? "rb" : "r+b");
#else
    outf = fdopen(fd, readonly ? "rb" : "r+b");
#endif
    if (outf == NULL)
    {
        close(fd);
        rogue_score_error(JSTR("スコアファイルを開けませんでした。",
                                "Could not open score file."));
        return;
    }
    if (!rogue_score_lock_acquire(outf))
    {
        fprintf(stderr, "%s: %s\n",
                JSTR("スコアのロックを取得できませんでした",
                     "Could not lock score file"), score_path);
        fclose(outf);
        return;
    }
    if (!rogue_score_load(outf, top_ten, old_raw, &old_format))
    {
        rogue_score_error(JSTR("スコアの形式が不正です。ファイルは変更していません。",
                                "Invalid score format; file was not changed."));
        rogue_score_lock_release(outf);
        fclose(outf);
        return;
    }
    if (old_format && !readonly &&
        !rogue_score_migrate(outf, score_path, old_raw))
    {
        rogue_score_lock_release(outf);
        fclose(outf);
        return;
    }
    /*
     * Insert her in list if need be
     */
    if (!waswizard)
    {
	for (scp = top_ten; scp < &top_ten[NUMTOP]; scp++)
	    if (amount > scp->sc_score)
		break;
	if (scp < &top_ten[NUMTOP])
	{
	    for (sc2 = &top_ten[NUMTOP-1]; sc2 > scp; sc2--)
		*sc2 = *(sc2-1);
	    scp->sc_score = amount;
	    rogue_utf8_copy(scp->sc_name, sizeof scp->sc_name, whoami);
	    scp->sc_flags = flags;
	    if (flags == 2)
		scp->sc_level = max_level;
	    else
		scp->sc_level = level;
	    scp->sc_monster = monst;
	    #ifdef _WIN32
	    scp->sc_uid = 0;
#else
	    scp->sc_uid = getuid();
#endif
	}
    }
    /* Normal scoring is committed before displaying scores, so no lock is
     * held during terminal output or the game-over Return-key wait.  Wizard
     * editing uses a second, freshly locked read after collecting deletions. */
    if (prflags != 2)
    {
        int saved = TRUE;
        if (!readonly)
            saved = rogue_score_commit(outf, (char *)top_ten,
                                       sizeof top_ten);
        rogue_score_lock_release(outf);
        if (fclose(outf) != 0)
            saved = FALSE;
        outf = NULL;
        if (!saved)
        {
            rogue_score_error(JSTR("スコア保存が完了していません。",
                                    "Score was not saved successfully."));
            return;
        }
    }
    else
        rogue_score_lock_release(outf);

    /* Print the list, including an empty list if -s found no file. */
display_scores:
    score_clear_plain_screen(flags);
    if (jrogue_lang_is_japanese)
	printf("\nトップ%dの冒険者:\n    得点 名前\n", NUMTOP);
    else
	printf("\nTop Ten Adventurers:\nRank\tScore\tName\n");
    for (scp = top_ten; scp < &top_ten[NUMTOP]; scp++) {
	if (scp->sc_score) {
	    if (jrogue_lang_is_japanese)
	    {
		if (scp->sc_flags == 0)
		{
		    killer = killname(scp->sc_monster);
		    printf("%2ld %5d %s: 地下%d階にて%s%s。",
			(long)(scp - top_ten + 1), scp->sc_score, scp->sc_name,
			scp->sc_level, killer,
			isupper(scp->sc_monster) ? "と戦いて死す" : "により死す");
		}
		else if (scp->sc_flags == 1)
		    printf("%2ld %5d %s: 地下%d階にて逃亡す。",
			(long)(scp - top_ten + 1), scp->sc_score, scp->sc_name,
			scp->sc_level);
		else
		    printf("%2ld %5d %s: 完全勝利者。",
			(long)(scp - top_ten + 1), scp->sc_score, scp->sc_name);
	    }
	    else
	    {
		printf("%ld\t%d\t%s: %s on level %d", (long)(scp - top_ten + 1),
		    scp->sc_score, scp->sc_name, reason[scp->sc_flags],
		    scp->sc_level);
		if (scp->sc_flags == 0) {
		    fputs(JSTR("", " by a"), stdout);
		    killer = killname(scp->sc_monster);
		    if (*killer == 'a' || *killer == 'e' || *killer == 'i' ||
			*killer == 'o' || *killer == 'u')
			    putchar('n');
		    printf(" %s", killer);
		}
		printf(".");
	    }
	    if (prflags == 1)
	    {
#ifdef _WIN32
                printf(" (%d)", scp->sc_uid);
#else
		struct passwd *pp;
		if ((pp = getpwuid(scp->sc_uid)) == NULL)
		    printf(" (%d)", scp->sc_uid);
		else
		    printf(" (%s)", pp->pw_name);
#endif
		putchar('\n');
	    }
	    else if (prflags == 2)
	    {
		fflush(stdout);
		fgets(prbuf, sizeof prbuf, stdin);
		prbuf[strcspn(prbuf, "\n")] = '\0';
		if (prbuf[0] == 'd')
		{
                    if (deleted_count < NUMTOP)
                        deleted[deleted_count++] = *scp;
		    for (sc2 = scp; sc2 < &top_ten[NUMTOP-1]; sc2++)
			*sc2 = *(sc2 + 1);
		    top_ten[NUMTOP-1].sc_score = 0;
		    for (i = 0; i < 80; i++)
			top_ten[NUMTOP-1].sc_name[i] = rnd(255);
		    top_ten[NUMTOP-1].sc_flags = RN;
		    top_ten[NUMTOP-1].sc_level = RN;
		    top_ten[NUMTOP-1].sc_monster = RN;
		    scp--;
		}
	    }
	    else
		putchar('\n');
	}
    }
    if (prflags == 2)
    {
        /* Another game may have updated the scoreboard while the wizard
         * chose entries.  Re-read it under a new lock, and only delete
         * records matching the entries actually displayed to the wizard. */
        if (deleted_count > 0 && rogue_score_lock_acquire(outf))
        {
            struct sc_ent latest[NUMTOP];
            int di, j, k, modified = FALSE;
            int latest_old = FALSE;
            unsigned char latest_raw[ROGUE_SCORE_OLD_TOP * sizeof(struct sc_ent)];
            if (rogue_score_load(outf, latest, latest_raw, &latest_old) &&
                !latest_old)
            {
                for (di = 0; di < deleted_count; di++)
                    for (j = 0; j < NUMTOP; j++)
                        if (latest[j].sc_score == deleted[di].sc_score &&
                            latest[j].sc_flags == deleted[di].sc_flags &&
                            latest[j].sc_level == deleted[di].sc_level &&
                            latest[j].sc_uid == deleted[di].sc_uid &&
                            latest[j].sc_monster == deleted[di].sc_monster &&
                            memcmp(latest[j].sc_name, deleted[di].sc_name,
                                   sizeof latest[j].sc_name) == 0)
                        {
                            for (k = j; k < NUMTOP - 1; k++)
                                latest[k] = latest[k + 1];
                            memset(&latest[NUMTOP - 1], 0,
                                   sizeof latest[NUMTOP - 1]);
                            modified = TRUE;
                            break;
                        }
                if (modified)
                    rogue_score_commit(outf, (char *)latest, sizeof latest);
            }
            else
                fprintf(stderr, "%s\n", JSTR("スコアを読み直せませんでした。",
                                             "Could not re-read the score."));
            rogue_score_lock_release(outf);
        }
        else if (deleted_count > 0)
            fprintf(stderr, "%s: %s\n",
                    JSTR("スコアのロックを取得できませんでした",
                         "Could not lock score file"), score_path);
        fclose(outf);
    }
#ifdef _WIN32
    rogue_windows_wait_for_score_exit(JSTR("［リターンを押すと終了します］",
                                          "[Press return to exit]"));
#endif
}

void total_winner(void)
{
    register struct linked_list *item;
    register struct object *obj;
    register int worth;
    register char c;
    register int oldpurse;

    rogue_vt_clear_window(stdscr);
    clear();
    standout();
    addstr("                                                               \n");
    addstr("  @   @               @   @           @          @@@  @     @  \n");
    addstr("  @   @               @@ @@           @           @   @     @  \n");
    addstr("  @   @  @@@  @   @   @ @ @  @@@   @@@@  @@@      @  @@@    @  \n");
    addstr("   @@@@ @   @ @   @   @   @     @ @   @ @   @     @   @     @  \n");
    addstr("      @ @   @ @   @   @   @  @@@@ @   @ @@@@@     @   @     @  \n");
    addstr("  @   @ @   @ @  @@   @   @ @   @ @   @ @         @   @  @     \n");
    addstr("   @@@   @@@   @@ @   @   @  @@@@  @@@@  @@@     @@@   @@   @  \n");
    addstr("                                                               \n");
    addstr(JSTR("     おめでとう！  君はようやく太陽の光のもとにたどりついた。  \n", "     Congratulations, you have made it to the light of day!    \n"));
    standend();
    addstr(JSTR("\n     そして、運命の洞窟から生きて戻った精鋭の一人となった。    \n", "\nYou have joined the elite ranks of those who have escaped the\n"));
    addstr(JSTR("     君は故郷へ帰り、すべての戦利品を売って大金を手に入れ、    \n", "Dungeons of Doom alive.  You journey home and sell all your loot at\n"));
    addstr(JSTR("     戦士ギルドに迎え入れられたということである・・・。        \n", "a great profit and are admitted to the Fighters' Guild.\n"));
    mvaddstr(ROGUE_SCREEN_LINES - 1, 0, JSTR("--スペースを押してください--", "--Press space to continue--"));
#ifdef _WIN32
    rogue_refresh_utf8();
#else
    refresh();
#endif
    wait_for_window(stdscr, ' ');
    rogue_vt_clear_window(stdscr);
    clear();
    mvaddstr(0, 0, JSTR("    価値  持ちもの", "   Worth  Item"));
    oldpurse = purse;
    for (c = 'a', item = pack; item != NULL; c++, item = next(item))
    {
	worth = 0; /* Unknown item types have no resale value. */
	obj = (struct object *) ldata(item);
	switch (obj->o_type)
	{
	    when FOOD:
		worth = 2 * obj->o_count;
	    when WEAPON:
		switch (obj->o_which)
		{
		    when MACE: worth = 8;
		    when SWORD: worth = 15;
		    when BOW: worth = 75;
		    when ARROW: worth = 1;
		    when DAGGER: worth = 2;
		    when ROCK: worth = 1;
		    when TWOSWORD: worth = 30;
		    when SLING: worth = 1;
		    when DART: worth = 1;
		    when CROSSBOW: worth = 15;
		    when BOLT: worth = 1;
		    when SPEAR: worth = 2;
		    otherwise: worth = 0;
		}
		worth *= (1 + (10 * obj->o_hplus + 10 * obj->o_dplus));
		worth *= obj->o_count;
		obj->o_flags |= ISKNOW;
	    when ARMOR:
		switch (obj->o_which)
		{
		    when LEATHER: worth = 5;
		    when RING_MAIL: worth = 30;
		    when STUDDED_LEATHER: worth = 15;
		    when SCALE_MAIL: worth = 3;
		    when CHAIN_MAIL: worth = 75;
		    when SPLINT_MAIL: worth = 80;
		    when BANDED_MAIL: worth = 90;
		    when PLATE_MAIL: worth = 400;
		    otherwise: worth = 0;
		}
		worth *= (1 + (10 * (a_class[obj->o_which] - obj->o_ac)));
		obj->o_flags |= ISKNOW;
	    when SCROLL:
		s_know[obj->o_which] = TRUE;
		worth = s_magic[obj->o_which].mi_worth;
		worth *= obj->o_count;
	    when POTION:
		p_know[obj->o_which] = TRUE;
		worth = p_magic[obj->o_which].mi_worth;
		worth *= obj->o_count;
	    when RING:
		obj->o_flags |= ISKNOW;
		r_know[obj->o_which] = TRUE;
		worth = r_magic[obj->o_which].mi_worth;
		if (obj->o_which == R_ADDSTR || obj->o_which == R_ADDDAM ||
		    obj->o_which == R_PROTECT || obj->o_which == R_ADDHIT)
		{
			if (obj->o_ac > 0)
			    worth += obj->o_ac * 20;
			else
			    worth = 50;
		}
	    when STICK:
		obj->o_flags |= ISKNOW;
		ws_know[obj->o_which] = TRUE;
		worth = ws_magic[obj->o_which].mi_worth;
		worth += 20 * obj->o_charges;
	    when AMULET:
		worth = 1000;
	}
	move(c - 'a' + 1, 0);
	printw("%c) %5d  ", c, worth);
	rogue_waddstr_utf8(stdscr, inv_name(obj, FALSE));
	purse += worth;
    }
    mvprintw(c - 'a' + 1, 0, JSTR("   %5d  金塊          ", "   %5d  Gold Pieces          "), oldpurse);
#ifdef _WIN32
    rogue_refresh_utf8();
#else
    refresh();
#endif
    score(purse, 2, 0);
    exit(0);
}

char * killname(char monst)
{
    if (isupper(monst))
	return monsters[monst-'A'].m_name;
    else
	switch (monst)
	{
	    case 'a':
		return (char *) JSTR("矢", "arrow");
	    case 'd':
		return (char *) JSTR("毒投げ矢", "dart");
	    case 'b':
		return (char *) JSTR("ボルト", "bolt");
	}
    return (char *) JSTR("何者か", "something");
}
