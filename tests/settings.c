// The settings a level brings, of src/settings.c, laid over a profile's on the
// card. Run by tests/run.sh; prints what went wrong and how much.

#include "../src/settings.c"

#define MOD "custom-3987"
#define ENGINE 2

// What the builder of TRCustoms 3987 set, as conversions before 1.2 wrote it.
#define FIXED \
    "{\n  \"fps\": 30,\n  \"aspect_mode\": \"16:9\",\n  \"gamma\": 1.5,\n" \
    "  \"text_scale\": 1.4,\n  \"enable_vsync\": false\n}"
#define LOOK "{\n  \"fps\": 30,\n  \"gamma\": 1.5,\n  \"text_scale\": 1.4\n}"
#define SCREEN "{\n  \"aspect_mode\": \"16:9\",\n  \"enable_vsync\": false\n}"

static const char *m_Dir = NULL;
static char *m_Root = NULL;
static char *m_Own = NULL;
static int m_Case = 0;
static int m_Wrong = 0;

static char *profile_file(const char *const name)
{
    return xasprintf("%s/%s", m_Own, name);
}

static void put(char *const path, const char *const text)
{
    if (text == NULL) {
        unlink(path);
    } else if (!make_parent_dirs(path) || !write_file_atomic(path, text, strlen(text))) {
        printf("cannot write %s\n", path);
        exit(2);
    }
    free(path);
}

static void put_level(const char *const starting, const char *const screen)
{
    put(xasprintf("%s/games/" MOD "/" STARTING_SETTINGS, m_Root), starting);
    put(xasprintf("%s/games/" MOD "/" DEVICE_SETTINGS, m_Root), screen);
}

// A card of its own for each case.
static void begin(const char *const starting, const char *const screen)
{
    free(m_Root);
    free(m_Own);
    m_Root = xasprintf("%s/%d/trx", m_Dir, ++m_Case);
    m_Own = xasprintf("%s/%d/profile", m_Dir, m_Case);
    put_level(starting, screen);
}

static void start_with(const bool is_played)
{
    char *const own_path = profile_file("TR2X.json5");
    if (!take_starting_settings(m_Root, m_Own, MOD, ENGINE, own_path, is_played)) {
        printf("case %d: the card refused\n", m_Case);
        m_Wrong++;
    }
    free(own_path);
}

static void start(void)
{
    start_with(true);
}

// The profile's settings are these, no more and no less.
static void expect(const char *const name, const char *const wanted_text)
{
    char *const own_path = profile_file("TR2X.json5");
    char *text = NULL;
    read_file(own_path, &text, NULL);
    cJSON *const own = text != NULL ? cJSON_Parse(text) : NULL;
    cJSON *const wanted = cJSON_Parse(wanted_text);
    bool same = cJSON_GetArraySize(own) == cJSON_GetArraySize(wanted);
    const cJSON *item;
    cJSON_ArrayForEach(item, wanted)
    {
        const cJSON *const has = cJSON_GetObjectItemCaseSensitive(own, item->string);
        same = same && has != NULL && is_same(has, item);
    }
    printf("%s %s\n", same ? "ok   " : "WRONG", name);
    if (!same) {
        printf("%s\n", text != NULL ? text : "no settings");
        m_Wrong++;
    }
    cJSON_Delete(wanted);
    cJSON_Delete(own);
    free(text);
    free(own_path);
}

static void test_new_profile(void)
{
    begin(FIXED, NULL);
    start();
    expect("a new profile, the level from before", LOOK);
    begin(LOOK, SCREEN);
    start();
    expect("a new profile, a new package of the level", LOOK);

    // The settings all games shared once are the player's own.
    begin(FIXED, NULL);
    put(profile_file("TR2X.json5"), "{\"aspect_mode\":\"16:9\",\"music_volume\":3}");
    start();
    expect("what the player had before the level stays",
        "{\"aspect_mode\":\"16:9\",\"music_volume\":3,\"fps\":30,\"gamma\":1.5,\"text_scale\":1.4}");
}

// A profile that took the builder's settings with the screen's among them.
static void take_all(const char *const own, const bool is_text_kept)
{
    char version[9];
    version_of(FIXED, version);
    put(profile_file(STARTING_MARK), version);
    put(profile_file(STARTING_TAKEN), is_text_kept ? FIXED : NULL);
    put(profile_file("TR2X.json5"), own);
}

static void test_played(const bool is_text_kept, const bool is_new_package)
{
    printf("a profile that kept %s, %s\n", is_text_kept ? "the text" : "the version",
        is_new_package ? "a new package" : "the level from before");

    begin(FIXED, NULL);
    take_all("{\"aspect_mode\":\"16:9\",\"enable_vsync\":false,\"fps\":30,\"gamma\":1.5,"
             "\"text_scale\":1,\"music_volume\":3}", is_text_kept);
    if (is_new_package) {
        put_level(LOOK, SCREEN);
    }
    start();
    expect("the builder's screen goes, the rest and the player's stay",
        "{\"fps\":30,\"gamma\":1.5,\"text_scale\":1,\"music_volume\":3}");

    put(profile_file("TR2X.json5"), "{\"aspect_mode\":\"16:9\",\"enable_vsync\":true,\"gamma\":1.5}");
    start();
    expect("what the player picks afterwards stays",
        "{\"aspect_mode\":\"16:9\",\"enable_vsync\":true,\"gamma\":1.5}");
    put_level("{\n  \"gamma\": 2\n}", SCREEN);
    start();
    expect("also when the level brings other settings",
        "{\"aspect_mode\":\"16:9\",\"enable_vsync\":true,\"gamma\":2}");

    begin(FIXED, NULL);
    take_all("{\"aspect_mode\":\"4:3\",\"enable_vsync\":true,\"gamma\":1.5}", is_text_kept);
    if (is_new_package) {
        put_level(LOOK, SCREEN);
    }
    start();
    // What the player's file lacks of the level's comes back with it.
    expect("what the player changed stays",
        "{\"aspect_mode\":\"4:3\",\"enable_vsync\":true,\"gamma\":1.5,\"fps\":30,\"text_scale\":1.4}");
}

// Ten levels brought no settings until 1.2, as their files end in zero bytes.
static void test_first_settings(void)
{
    const char *const BROUGHT = "{\n  \"fps\": 30,\n  \"music_volume\": 0.5,\n"
                                "  \"text_scale\": 1.4,\n  \"maximum_save_slots\": 20\n}";
    const char *const HAS = "{\"fps\":60,\"music_volume\":0.3,\"text_scale\":1.0,"
                            "\"maximum_save_slots\":24,\"x\":1}";
    begin(BROUGHT, NULL);
    put(profile_file("TR2X.json5"), HAS);
    start_with(true);
    expect("the first settings leave what the player changed, and all places to save in",
        "{\"fps\":30,\"music_volume\":0.3,\"text_scale\":1.4,\"maximum_save_slots\":24,\"x\":1}");

    begin(BROUGHT, NULL);
    put(profile_file("TR2X.json5"), HAS);
    start_with(false);
    expect("but go over the settings all games shared once",
        "{\"fps\":30,\"music_volume\":0.5,\"text_scale\":1.4,\"maximum_save_slots\":24,\"x\":1}");

    // The level had a few settings before, from its original program.
    begin("{\n  \"lighting_contrast\": \"high\"\n}", NULL);
    put(profile_file("TR2X.json5"), HAS);
    start_with(true);
    put_level(BROUGHT, NULL);
    start_with(true);
    expect("the same for those that are new in a later package",
        "{\"fps\":30,\"music_volume\":0.3,\"text_scale\":1.4,\"maximum_save_slots\":24,\"x\":1,"
        "\"lighting_contrast\":\"high\"}");
}

// A package from between the one the profile took from and those without the
// builder's screen, and only the version kept.
static void test_package_between(void)
{
    begin("{\n  \"aspect_mode\": \"16:9\",\n  \"gamma\": 1.5,\n  \"fps\": 30\n}", NULL);
    take_all("{\"aspect_mode\":\"16:9\",\"gamma\":2}", false);
    start();
    expect("the builder's screen goes with a package from in between",
        "{\"gamma\":2,\"fps\":30}");
}

// TRX counted its volumes from 0 to 10 and named some choices by numbers once,
// which it cannot read any more: it writes what it usually starts with instead.
static void test_older_counting(void)
{
    const char *const EARLIER =
        "{\n  \"sound_volume\": 3,\n  \"music_volume\": 3,\n  \"texture_filter\": 1\n}";
    const char *const NOW = "{\n  \"sound_volume\": 0.3,\n  \"music_volume\": 0.3,\n"
                            "  \"texture_filter\": \"bilinear\",\n  \"master_volume\": 1,\n"
                            "  \"ambient_volume\": 0.3\n}";
    begin(EARLIER, NULL);
    start();
    put(profile_file("TR2X.json5"),
        "{\"sound_volume\":1,\"music_volume\":1,\"texture_filter\":\"point\","
        "\"master_volume\":0.8,\"ambient_volume\":1}");
    put_level(NOW, NULL);
    start();
    expect("volumes TRX could not read reach a player who left them alone", NOW);

    begin(EARLIER, NULL);
    start();
    put(profile_file("TR2X.json5"),
        "{\"sound_volume\":1,\"music_volume\":0.4,\"texture_filter\":\"point\","
        "\"master_volume\":0.8,\"ambient_volume\":1}");
    put_level(NOW, NULL);
    start();
    expect("and turn up nothing for one who turned any down",
        "{\"sound_volume\":1,\"music_volume\":0.4,\"texture_filter\":\"bilinear\","
        "\"master_volume\":0.8,\"ambient_volume\":1}");
}

int main(const int argc, char **const argv)
{
    setlinebuf(stdout);
    m_Dir = argv[1];
    test_new_profile();
    for (int i = 0; i < 4; i++) {
        test_played((i & 1) != 0, (i & 2) != 0);
    }
    test_package_between();
    test_first_settings();
    test_older_counting();
    free(m_Root);
    free(m_Own);
    printf("%d wrong\n", m_Wrong);
    return m_Wrong != 0;
}
