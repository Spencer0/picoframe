// The browser, looked at from the inside: this file includes it whole.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/web.c"

void check(int ok, int line, const char *what);
void shot(const char *dir, const char *name);
#define CHECK(x) check(!!(x), __LINE__, #x)
#define TAP(x, y) (app_touch(DOWN, x, y, now), app_touch(UP, x, y, now))

void test_web(const char *dir, uint64_t now) {
    // The browser, on a page like those of Hacker News
    static const char page[] = "<html><head><title>A &amp; B</title><style>p{x:y}</style></head><body><nav>way in</nav><table>"
        "<tr class='athing submission'><td class=title><span class=rank>1.</span></td><td class=votelinks><center><a href='vote?x'>up</a></center></td>"
        "<td class=title><span class=titleline><a href='item?id=1&amp;p=2'>First &lt;story&gt; caf\xc3\xa9 \xe2\x80\x94 ok</a></span></td></tr>"
        "<tr><td class=subtext><a href=/abs>9 comments</a></td></tr>"
        "<tr class='athing comtr'><td class=ind indent=2></td><td>a reply</td></tr></table>"
        "<script>if (a < b) '</p>';</script><!-- <p>no</p> --><pre>x  y\n  z</pre><p>unfinished <b>bold <i>both</b> <a href=\"mailto:x\">mail</a>";
    app_start(WEB, now);
    web_show(page, sizeof page - 1);
    app_draw(now);
    shot(dir, "web");
    CHECK(!strcmp(title, "A & B") && nlinks == 4); // the hidden vote counts too
    CHECK(!strcmp(text + runs[0].text, "1.") && !strcmp(text + runs[1].text, "First <story> cafe -- ok") && runs[0].y == runs[1].y);
    CHECK(runs[3].x == 48 + 88 && !strcmp(text + runs[3].text, "a reply") && runs[5].font == F_MONO && runs[5].y == runs[4].y && runs[6].y > runs[5].y);
    for (int i = 0; i < nruns; i++) CHECK(!strstr(text + runs[i].text, "way") && !strstr(text + runs[i].text, "no") && !strstr(text + runs[i].text, "if ("));
    TAP(600, 60);
    CHECK(typing);
    TAP(175, 60);
    CHECK(!typing && nruns > 5); // back to the same page
    char where[100];
    CHECK(link_at(300, runs[1].y + 100) == runs[1].link && !strcmp(text + links[runs[1].link], "item?id=1&p=2"));
    static const char *const joined[][3] = {
        {"http://a.test/x/y?z", "item?id=1", "http://a.test/x/item?id=1"}, {"http://a.test/x/y?z", "/abs#part", "http://a.test/abs"},
        {"http://a.test", "b", "http://a.test/b"}, {"http://a.test/x?q=a/b", "?r", "http://a.test/x?r"}, {"https://a.test/x", "//b.test/c", "https://b.test/c"},
        {"http://a.test/", "HTTPS://c.test", "HTTPS://c.test"}, {"http://a.test/x/", "y:z/../", ""}, {"http://a.test/x/", "javascript:1", ""}};
    for (int i = 0; i < 8; i++) CHECK(url_join(joined[i][0], joined[i][1], where, sizeof where) == !!joined[i][2][0] && (!joined[i][2][0] || !strcmp(where, joined[i][2])));
    static char junk[40000];
    for (int round = 0; round < 300; round++) { // damaged pages
        static const char *const bits[] = {"<", ">", "</", "<p>", "<a href=\"", "\"", "'", "&", "&#", ";", "<table><tr><td>", "</main>", "<main>", "<script>", "<!--", "-->", "\xe2\x80", "\xf0", " ", "\n", "word",
                                           "<pre>", "<li>", "<ol>", "</ol>", "</ul>", "<h1>", "<title>", "=", "/", "<td class=ind indent=999999>", "<blockquote>", "wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww", "<img alt='pic'>", "<br>"};
        int n = 0;
        while (n < 39000) {
            const char *b = bits[rand() % 35];
            memcpy(junk + n, b, strlen(b)), n += (int)strlen(b);
        }
        web_show(junk, n);
        for (int i = 0; i < 3; i++) app_draw(now);
        TAP(rand() % W, 200 + rand() % 500), app_touch(DOWN, 600, 700, now), app_touch(MOVE, 600, rand() % 600 - 5000, now), app_touch(UP, 600, 0, now), app_draw(now);
    }
    app_start(HOME, now);
}
