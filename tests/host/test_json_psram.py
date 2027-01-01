"""31 Dec: a talk without the Mac held its request as ~270 small JSON blocks in internal RAM, which went to 7 KB. main.c sends all of
cJSON's memory to slow memory; here its own function and hook line with the real cJSON."""
import os, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware"
MAIN = (FW / "main/main.c").read_text()
CJ = pathlib.Path(os.environ.get("IDF_PATH", pathlib.Path.home() / "esp/esp-idf")) / "components/json/cJSON"


@unittest.skipUnless((CJ / "cJSON.c").exists(), "needs ESP-IDF's cJSON")
class JsonPsram(unittest.TestCase):
    def test_every_block_there_and_back(self):
        fn = next(l for l in MAIN.splitlines() if l.startswith("static void *json_malloc("))
        hook = re.search(r"cJSON_InitHooks\(.*?\}\);", MAIN)[0]
        src = """
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
static int slow, fast, out, full;
static void *heap_caps_malloc_prefer(size_t n, int k, int a, int b) { (void)k;
    if (full && a & MALLOC_CAP_SPIRAM) a = b;
    if (a & MALLOC_CAP_SPIRAM) slow++; else fast++;
    out++; return malloc(n); }
static void heap_caps_free(void *p) { if (p) out--; free(p); }
""" + fn + """
int main(void) {
    """ + hook + """
    cJSON *o = cJSON_CreateObject(), *t = cJSON_AddArrayToObject(o, "tools");
    for (int i = 0; i < 40; i++) { cJSON *f = cJSON_CreateObject(); cJSON_AddStringToObject(f, "name", "look_up"); cJSON_AddItemToArray(t, f); }
    char *s = cJSON_PrintUnformatted(o); cJSON *b = cJSON_Parse(s);
    int n = b ? cJSON_GetArraySize(cJSON_GetObjectItem(b, "tools")) : -1, was = fast;
    cJSON_free(s); cJSON_Delete(o); cJSON_Delete(b);
    full = 1; o = cJSON_Parse("{\\"a\\":1}"); int fell = o && fast > was; cJSON_Delete(o);   /* slow memory full: as before */
    printf("%d %d %d %d %d", slow > 200, was, n, fell, out);
    return 0; }
"""
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(src)
            subprocess.run(["cc", "-w", f"-I{CJ}", str(c), str(CJ / "cJSON.c"), "-o", d + "/t", "-lm"], check=True)
            self.assertEqual(subprocess.run([d + "/t"], capture_output=True, text=True).stdout, "1 0 40 1 0")

    def test_first_thing_at_start(self):
        body = MAIN[MAIN.index("void app_main(void)\n{\n"):]
        self.assertLess(body.index("cJSON_InitHooks"), min(body.index("xQueueCreate"), body.index("_init(")))
        for other in (FW / "main").glob("*.c"):
            if other.name != "main.c":
                self.assertNotIn("cJSON_InitHooks", other.read_text(), other.name)


if __name__ == "__main__":
    unittest.main()
