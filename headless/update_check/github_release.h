/*
 * ProsperoEden - Updates from a GitHub repository's releases instead of the homebrew.page catalog.
 * SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A build that names a repository (EDEN_UPDATE_REPOSITORY, headless/CMakeLists.txt) asks GitHub
 * for that repository's newest release instead of asking the catalog, and fills the same offer
 * the catalog's check does (self_update.h), so the download, the staging by the helper and the
 * update dialog are the kit's, unchanged:
 *
 *   1. https://api.github.com/repos/<owner/name>/releases/latest: the newest release that is
 *      neither a draft nor a pre-release. Its tag must be a content version as tools/ci/
 *      make-dist.py names it ("v1.005.100" for contentVersion 01.005.100), higher than the
 *      running one. A repository that was renamed answers with a redirect to its new address,
 *      https://api.github.com/repositories/<its number>/releases/latest, which is followed (to
 *      that address alone);
 *   2. its files must include SHA256SUMS and a ZIP named "<anything>-<tag>.zip"
 *      ("Nightshade-v1.005.100.zip"), all uploaded;
 *   3. SHA256SUMS (small, downloaded like the ZIP) must list exactly one of those ZIPs, on one
 *      well-formed line: that is the ZIP, and that SHA-256 is the one the download and the helper
 *      then check it against, as they check the catalog's.
 * Anything else is no offer: no release, GitHub's rate limit (60 requests an hour from one
 * address), an answer that can't be read, a release without both files.
 *
 * Trust. A build with EDEN_UPDATE_GITHUB_PUBLIC_KEY authenticates the exact SHA256SUMS bytes
 * against the raw detached SHA256SUMS.sig and the built-in publisher key, including test builds.
 * The default build uses TLS to GitHub and the release's SHA256SUMS. The catalog authenticates
 * its own manifest separately. The update helper checks the title ID and version in the ZIP.
 *
 * Test builds (Settings > Diagnostics > Test builds, github_release_test_check) ask the
 * repository's list of releases instead, https://api.github.com/repos/<owner/name>/releases?
 * per_page=100, where its pre-releases are too, and offer the newest release, a pre-release or
 * not, of the installed version's own line: the same first two numbers ("01.010"), a higher
 * third. A 01.010.xxx install is never offered 01.011.000 or 01.012.001, whatever the list holds:
 * those are other apps' lines. That release then goes the same way as above from step 2: its
 * SHA256SUMS, its ZIP, the same download and helper.
 *
 * C11; also compiles as C++. The decisions build without a network (UPDATE_CHECK_NO_NETWORK) and
 * are tested on the host (headless/update_check_check.cpp).
 */
#ifndef PROSPEROEDEN_GITHUB_RELEASE_H
#define PROSPEROEDEN_GITHUB_RELEASE_H

#include "self_update.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define GITHUB_RELEASE_HOST "https://api.github.com/"
#define GITHUB_RELEASE_API GITHUB_RELEASE_HOST "repos/"
/* Redirects of the release's request followed, to a renamed repository's address only. */
#define GITHUB_RELEASE_REDIRECTS 3
/* The release's files whose name ends in -<tag>.zip that are told apart by SHA256SUMS; a release
 * with more is not offered. */
#define GITHUB_RELEASE_MAX_ZIPS 8
/* The release's answer with its notes: GitHub allows 125,000 characters of them, which in
 * Chinese or Japanese is some 380 KB, and a release's files take about 1.4 KB each. */
#define GITHUB_RELEASE_MAX_ANSWER (1024u * 1024u)
/* SHA256SUMS: a line or a few. */
#define GITHUB_RELEASE_MAX_SUMS 4096u
/* As the catalog bounds release_notes (self_update_offer.notes). */
#define GITHUB_RELEASE_NOTES_CHARACTERS 4000u
/* Test builds: the releases of the list's first page, GitHub's largest (newest first, roughly:
 * GitHub's order is not the versions', so every one of them is looked at). */
#define GITHUB_RELEASE_LIST_PAGE 100
/* That page's answer: some 8 KB a release with its notes and files, 200 KB for 24 of them. */
#define GITHUB_RELEASE_MAX_LIST_ANSWER (4u * 1024u * 1024u)

    typedef enum github_release_reason
    {
        GITHUB_RELEASE_NEWER = 0,           /* offered */
        GITHUB_RELEASE_NOT_NEWER = 1,       /* the newest release is this version or older */
        GITHUB_RELEASE_BAD_ARGUMENT = 2,    /* repository, name or installed version unusable */
        GITHUB_RELEASE_NETWORK = 3,         /* the request failed; see platform_error */
        GITHUB_RELEASE_NONE = 4,            /* HTTP 404: no release (pre-releases don't count) */
        GITHUB_RELEASE_RATE_LIMITED = 5,    /* HTTP 403 or 429 */
        GITHUB_RELEASE_HTTP_STATUS = 6,     /* another HTTP status */
        GITHUB_RELEASE_BAD_RESPONSE = 7,    /* not the JSON GitHub documents */
        GITHUB_RELEASE_NOT_PUBLISHED = 8,   /* a draft or a pre-release */
        GITHUB_RELEASE_NOT_A_VERSION = 9,   /* its tag is not vN.NNN.NNN */
        GITHUB_RELEASE_NO_ZIP = 10,         /* no uploaded *-<tag>.zip of a size the kit takes */
        GITHUB_RELEASE_NO_SUMS = 11,        /* no uploaded SHA256SUMS */
        GITHUB_RELEASE_SUMS_UNREADABLE = 12, /* SHA256SUMS could not be downloaded */
        GITHUB_RELEASE_SUMS_NO_LINE = 13,   /* SHA256SUMS lists none of the ZIPs */
        GITHUB_RELEASE_SUMS_MALFORMED = 14, /* its line for a ZIP is malformed or repeated */
        GITHUB_RELEASE_SUMS_TWO_ZIPS = 15,  /* it lists two of them: which one is meant? */
        GITHUB_RELEASE_REDIRECT_REFUSED = 16, /* a redirect elsewhere than api.github.com, or too many */
        GITHUB_RELEASE_TOO_LARGE = 17,       /* an answer over GITHUB_RELEASE_MAX_ANSWER */
        GITHUB_RELEASE_TOO_MANY_ZIPS = 18,   /* more than GITHUB_RELEASE_MAX_ZIPS *-<tag>.zip */
        /* ProsperoEden, for another app's release (github_release_asset_check): */
        GITHUB_RELEASE_NO_HASH = 19,         /* neither SHA256SUMS nor a digest of the file */
        GITHUB_RELEASE_HASHES_DIFFER = 20,   /* SHA256SUMS and GitHub's digest of the file differ */
        GITHUB_RELEASE_BAD_TAG = 21,         /* a tag that can't be in a download's address */
        GITHUB_RELEASE_OWNER_CHANGED = 22,  /* a renamed repository's redirect led to another owner */
        GITHUB_RELEASE_BAD_SIGNATURE = 23   /* signed checksums could not be authenticated */
    } github_release_reason;

    /* What the check found, for the log. */
    typedef struct github_release_report
    {
        github_release_reason reason;
        int http_status;    /* of the release query's last answer; 0 when none arrived */
        int platform_error; /* the failed request's code, or 0 */
        int redirects;      /* followed (a renamed repository) */
        /* As the log may show them, on one line: printable ASCII as it is, anything else (a line
         * end, a space, a backslash, every byte of a non-ASCII character) as \xNN. */
        char tag[160];      /* the newest release's tag, once read (at most 39 bytes, escaped) */
        char zip[128];      /* the ZIP's file name, once known */
        /* Test builds (github_release_test_check): */
        int listed;         /* releases the list held */
        int prerelease;     /* the release chosen is a pre-release */
    } github_release_report;

    /* A release as releases/latest describes it, reduced to what the offer needs. */
    typedef struct github_release
    {
        char tag[40];       /* "v1.005.100" */
        char available[12]; /* its content version, "01.005.100" */
        /* Its files named "<anything>-<tag>.zip"; the one SHA256SUMS lists is the ZIP. */
        char zips[GITHUB_RELEASE_MAX_ZIPS][128];
        uint64_t zip_sizes[GITHUB_RELEASE_MAX_ZIPS];
        size_t zip_count;
        char zip[128];      /* "Nightshade-v1.005.100.zip", once chosen */
        uint64_t zip_size;
        uint64_t sums_size;
        char notes[16384];  /* plain text, as self_update_offer.notes */
        int notes_truncated;
        /* Test builds (github_release_evaluate_listed): */
        int prerelease;     /* a pre-release ("prerelease": true) */
        char title[128];    /* its title as GitHub has it ("name"), control characters as spaces;
                               empty when it has none or a longer one */
    } github_release;

    /* The content version a tag names, the inverse of make-dist.py's 'v' + removeprefix('0'):
     * "v1.005.100" -> "01.005.100", "v10.000.000" -> "10.000.000". 1 when `tag` is one. */
    int github_release_tag_version(const char *tag, char version[12]);

    /* 1 when `repository` is owner/name as GitHub allows them. */
    int github_release_repository_valid(const char *repository);

    /* https://api.github.com/repos/<repository>/releases/latest. Its length, 0 when the
     * repository isn't valid or `out` too small. */
    size_t github_release_url(char *out, size_t size, const char *repository);

    /* https://github.com/<repository>/releases/download/<tag>/<file>. Its length, or 0. */
    size_t github_release_file_url(char *out, size_t size, const char *repository, const char *tag,
                                   const char *file);

    /* 1 when a redirect of the release's request may be followed to `url`: the address GitHub
     * gives a renamed repository's newest release, exactly
     * https://api.github.com/repositories/<its number>/releases/latest. */
    int github_release_api_url_allowed(const char *url);

    /* Reads releases/latest's answer: the tag, the files named *-<tag>.zip and SHA256SUMS, the
     * notes. GITHUB_RELEASE_NEWER when it is to be offered once SHA256SUMS has chosen the ZIP
     * (github_release_choose), another reason otherwise. */
    github_release_reason github_release_evaluate(const char *json, size_t length,
                                                  const char *installed, github_release *release);

    /* The ZIP: the one of release->zips that SHA256SUMS lists, with its SHA-256 (lowercase).
     * GITHUB_RELEASE_NEWER when there is exactly one, on a well-formed line; then release->zip
     * and zip_size are set. */
    github_release_reason github_release_choose(github_release *release, const char *sums,
                                                size_t length, char sha256[65]);

    /* The SHA-256 SHA256SUMS gives `file` ("<64 hex>  <file>" or "<64 hex> *<file>", as
     * sha256sum writes them). 1: copied to sha256 (lowercase). 0: no line for the file.
     * -1: its line is malformed, or there are two. Lines for other files are not looked at. */
    int github_release_sums(const char *text, size_t length, const char *file, char sha256[65]);

    /* Release notes as the update dialog lays them out (pe/ui/update.cpp: paragraphs and list
     * items "- " on lines of their own, GitHub's "> [!WARNING]" callouts as "Warning: ...") from
     * the Markdown of a release: headings, emphasis and code marks and link addresses go, links
     * keep their text, a paragraph's lines are joined. At most `characters` characters (code
     * points), ending with a whole line when one fits; *truncated is set when some were left
     * out. Returns the length written (out is always terminated). */
    size_t github_release_notes(const char *markdown, size_t length, char *out, size_t size,
                                size_t characters, int *truncated);

    /* A short English word for a reason, for logs. */
    const char *github_release_reason_text(github_release_reason reason);

    /* The whole check against `repository`'s releases through the kit's platform: fills `offer`
     * as self_update_check() does; `name` is the app's name as the helper's notification says it
     * ("Nightshade was updated to v1.005.100"). Blocking. */
    self_update_check_result github_release_check(const self_update_platform *platform,
                                                  const char *repository, const char *name,
                                                  const char *title_id, const char *installed,
                                                  self_update_offer *offer,
                                                  github_release_report *report);

    /* A GitHub release check requiring a detached raw Ed25519 SHA256SUMS.sig.
     * key_hex is the configured public key (64 hexadecimal characters). */
    self_update_check_result github_release_check_signed(const self_update_platform *platform,
                                                         const char *repository, const char *name,
                                                         const char *title_id, const char *installed,
                                                         self_update_offer *offer, github_release_report *report,
                                                         const char *key_hex, int tests);
    self_update_check_result self_update_check_self_signed(const char *repository, const char *name,
                                                           self_update_offer *offer, github_release_report *report,
                                                           const char *key_hex, int tests);

    /* Where the update check asks: the catalog when `repository` is NULL or empty
     * (self_update_check(), exactly as without this file; `name` is not used and `report` is
     * left zeroed), that repository's releases otherwise. */
    self_update_check_result self_update_check_from(const self_update_platform *platform,
                                                    const char *repository, const char *name,
                                                    const char *title_id, const char *installed,
                                                    self_update_offer *offer,
                                                    github_release_report *report);

    /* The same for the running app, on the console (self_update_ps5.c): its title ID and
     * content version from its param.json, as self_update_check_self(). */
    self_update_check_result self_update_check_self_from(const char *repository, const char *name,
                                                         self_update_offer *offer,
                                                         github_release_report *report);

    /* ---- ProsperoEden: test builds (Settings > Diagnostics > Test builds) ------------------ */

    /* 1 when `version` is on `installed`'s line: both are content versions with the same first
     * two numbers. "01.010.009" is on the line of "01.010.008"; "01.011.000", "01.012.001",
     * "02.010.008" and "01.009.999" are not. */
    int github_release_same_line(const char *version, const char *installed);

    /* https://api.github.com/repos/<repository>/releases?per_page=100. Its length, or 0. */
    size_t github_release_list_url(char *out, size_t size, const char *repository);

    /* 1 when a redirect of the list's request may be followed to `url`: the address GitHub gives a
     * renamed repository's list, exactly
     * https://api.github.com/repositories/<its number>/releases?per_page=100. */
    int github_release_list_url_allowed(const char *url);

    /* From the list's answer, an array of releases each as releases/latest describes one: the
     * release to offer, a view of it in *release (it borrows `json`). It is the one with the
     * highest version of those on `installed`'s line (github_release_same_line) and newer than it,
     * a pre-release or not; drafts and tags that are not content versions are passed over.
     * GITHUB_RELEASE_NEWER: found. NOT_NEWER: none on the line is newer. NONE: the list is empty.
     * BAD_RESPONSE: not such an array (cut short, a release that isn't an object, a draft or
     * prerelease that isn't true or false, a tag twice), or two releases of the version chosen.
     * *listed, when given: the releases read. */
    github_release_reason github_release_pick(const char *json, size_t length, const char *installed,
                                              const char **release, size_t *release_length,
                                              int *listed);

    /* github_release_evaluate for the release github_release_pick chose: the same, except that a
     * pre-release is offered too (release->prerelease says so) and its title is kept
     * (release->title). A draft is still never offered. */
    github_release_reason github_release_evaluate_listed(const char *json, size_t length,
                                                         const char *installed,
                                                         github_release *release);

    /* github_release_check with test builds: the releases list (a renamed repository's redirect
     * followed, as for releases/latest), the release github_release_pick chooses, then its
     * SHA256SUMS and ZIP as github_release_check takes them. The offer is the same, with
     * offer->prerelease and offer->release_title set for a pre-release. `report` as above, and
     * report->listed and report->prerelease. Blocking. */
    self_update_check_result github_release_test_check(const self_update_platform *platform,
                                                       const char *repository, const char *name,
                                                       const char *title_id, const char *installed,
                                                       self_update_offer *offer,
                                                       github_release_report *report);

    /* self_update_check_from with test builds: the catalog when `repository` is NULL or empty
     * (it lists no test builds: self_update_check(), as without them), github_release_test_check
     * otherwise. */
    self_update_check_result self_update_check_tests_from(const self_update_platform *platform,
                                                          const char *repository, const char *name,
                                                          const char *title_id,
                                                          const char *installed,
                                                          self_update_offer *offer,
                                                          github_release_report *report);

    /* The same for the running app, on the console (self_update_ps5.c), as
     * self_update_check_self_from. */
    self_update_check_result self_update_check_self_tests(const char *repository, const char *name,
                                                          self_update_offer *offer,
                                                          github_release_report *report);

    /* ---- ProsperoEden: another app's release (Nightshade's Apps, headless/apps.h) ---------- */

    /* The newest release of a repository and one of its files, whatever its tag says. */
    typedef struct github_release_asset
    {
        char tag[40];     /* as GitHub has it: "01.000.090", "v1.005.100", "1.5.9" */
        uint64_t size;    /* the file's, as GitHub lists it */
        char sha256[65];  /* lowercase */
        int from_sums;    /* 1: the release's SHA256SUMS gives it; 0: GitHub's digest of the file */
        char url[512];    /* https://github.com/<repository>/releases/download/<tag>/<file> */
        char page[160];   /* https://github.com/<repository>/releases/tag/<tag> */
    } github_release_asset;

    /* releases/latest of `repository` (a renamed one's redirect followed, as for the app's own
     * update, but only to a repository of the same owner: the answer names where it is now, and
     * another owner's is GITHUB_RELEASE_OWNER_CHANGED, so nothing is installed from an account the
     * caller did not name), and its uploaded file named `file` ("PPSA99003.zip"). Its SHA-256 is the line
     * SHA256SUMS has for it when the release has a SHA256SUMS, otherwise the digest GitHub keeps of
     * every file it holds (the file's "digest", "sha256:<64 hex>"); when both are there they must
     * be the same, and with neither nothing is offered (GITHUB_RELEASE_NO_HASH). The download's
     * address is made from the repository, the tag and the name, not taken from the answer.
     * GITHUB_RELEASE_NEWER: found (newer or not is the caller's to say); `report` as above.
     * Blocking. */
    github_release_reason github_release_asset_check(const self_update_platform *platform,
                                                     const char *repository, const char *file,
                                                     github_release_asset *asset,
                                                     github_release_report *report);

#ifdef __cplusplus
}
#endif

#endif
