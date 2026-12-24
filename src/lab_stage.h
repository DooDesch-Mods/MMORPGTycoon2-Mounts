#pragma once
// Staged pictures for the store page, in the lab build only. A script writes the stage as JSON into the file that
// MOUNTS_LAB_STAGE names. Riders from the crowd take fixed marks, ride up to them and are photographed there,
// before the game draws its user interface.
// Included by plugin.cpp inside its namespace.
struct Mark {
    const Seat* seat = nullptr;
    V3 at{};  // where the rider is when the picture is taken
    float yaw = 0, speed = 0, turn = 0;
    void* toon = nullptr;
    uint64_t uid = 0;
    bool started = false;
};
struct Stage {
    int64_t id = 0;
    V3 eye{}, focus{};
    float fov = 0, seconds = 3, hide = 60;
    int tamed = -1;  // rider in the golden cloud
    bool cloud = false;
    std::string picture;
    std::vector<Mark> marks;
    uint64_t begin = 0, cast_done = 0;
};
Stage stage;
std::atomic<int> stage_grabs{-1};  // pictures taken in the frame that is being drawn, below 0 while nothing is wanted
std::set<void*> stage_types;

// Camera: the view of the stage replaces the update of the edit camera.
void* stage_table[7]{};
void* stage_camera = nullptr;
void stage_look(void* camera, float) {
    const V3 up{0, 1, 0};
    at<V3>(camera, 0x20) = up;
    reinterpret_cast<void (*)(void*, const V3*, const V3*, const V3*, float)>(image + 0x69460)(camera, &stage.eye, &stage.focus, &up, stage.fov);
}
void stage_camera_on() {
    if (stage_camera) return;
    void* const game = *reinterpret_cast<void**>(image + 0x13eb8f0);
    void* const camera = game ? at<void*>(game, 0x90) : nullptr;
    void* const edit = camera ? at<void*>(camera, 0x128) : nullptr;
    if (!edit || at<uintptr_t>(edit, 0) != image + 0x16eb080) throw std::runtime_error("The stage found no edit camera");
    std::memcpy(stage_table, reinterpret_cast<void*>(image + 0x16eb070), sizeof stage_table);
    stage_table[5] = reinterpret_cast<void*>(&stage_look);
    if (!(stage.fov > 0)) stage.fov = at<float>(edit, 0x34);
    at<void*>(edit, 0) = &stage_table[2];
    stage_camera = edit;
}
void stage_camera_off() {
    if (stage_camera) at<uintptr_t>(stage_camera, 0) = image + 0x16eb080;
    stage_camera = nullptr;
}

// The game clears only the depth before it draws the user interface over the finished world.
using Clear = void(APIENTRY*)(unsigned);
Clear original_clear = nullptr;
template <class F> F gl_function(const char* name) {
    const auto module = GetModuleHandleW(L"opengl32.dll");
    static const auto find = reinterpret_cast<void*(WINAPI*)(const char*)>(GetProcAddress(module, "wglGetProcAddress"));
    void* const found = find(name);
    return reinterpret_cast<F>(found ? found : reinterpret_cast<void*>(GetProcAddress(module, name)));
}
void stage_grab(int number) {
    static const auto get = gl_function<void(APIENTRY*)(unsigned, int*)>("glGetIntegerv");
    static const auto bind = gl_function<void(APIENTRY*)(unsigned, unsigned)>("glBindFramebuffer");
    static const auto read = gl_function<void(APIENTRY*)(int, int, int, int, unsigned, unsigned, void*)>("glReadPixels");
    static const auto store = gl_function<void(APIENTRY*)(unsigned, int)>("glPixelStorei");
    static const auto buffer = gl_function<void(APIENTRY*)(unsigned, unsigned)>("glBindBuffer");
    int view[4]{}, draw = 0, old = 0, pack = 0, align = 4;
    get(0x0BA2, view);
    get(0x8CA6, &draw);
    get(0x8CAA, &old);
    get(0x88ED, &pack);
    get(0x0D05, &align);
    if (view[2] < 640 || view[3] < 360) return;
    std::vector<unsigned char> pixels(size_t(view[2]) * size_t(view[3]) * 4);
    bind(0x8CA8, unsigned(draw));
    buffer(0x88EB, 0);
    store(0x0D05, 4);
    read(view[0], view[1], view[2], view[3], 0x80E1, 0x1401, pixels.data());
    buffer(0x88EB, unsigned(pack));
    store(0x0D05, align);
    bind(0x8CA8, unsigned(old));
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize = sizeof info;
    info.biWidth = view[2];
    info.biHeight = view[3];
    info.biPlanes = 1;
    info.biBitCount = 32;
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof file + sizeof info;
    file.bfSize = DWORD(file.bfOffBits + pixels.size());
    std::ofstream out(stage.picture + "_" + std::to_string(number) + ".bmp", std::ios::binary);
    out.write(reinterpret_cast<const char*>(&file), sizeof file);
    out.write(reinterpret_cast<const char*>(&info), sizeof info);
    out.write(reinterpret_cast<const char*>(pixels.data()), std::streamsize(pixels.size()));
}
void APIENTRY stage_clear(unsigned mask) {
    if (mask == 0x100 && stage_grabs >= 0 && stage_grabs < 6) stage_grab(stage_grabs++);
    original_clear(mask);
}

double stage_time() { return stage.cast_done ? double(GetTickCount64() - stage.cast_done) / 1000 : 0; }

Mark* stage_mark(void* toon) {
    for (auto& mark : stage.marks)
        if (mark.toon == toon) return mark.uid == at<uint64_t>(toon, game::uid) ? &mark : nullptr;
    return nullptr;
}
// Gives a free mark to a character in view. Different characters come first.
Mark* stage_cast(void* toon, const Sample& s) {
    if (!s.able || !at<uint8_t>(toon, game::detailed) || !at<uint8_t>(toon, game::visible)) return nullptr;
    void* const actor = at<void*>(toon, game::actor);
    void* const skeleton = actor ? skeleton_of(at<void*>(actor, 0)) : nullptr;
    if (!skeleton || !bones_of(skeleton).complete()) return nullptr;
    const V3 away = position_of(toon) - stage.focus;
    if (dot(away, away) > 90 * 90) return nullptr;
    void* const type = at<void*>(toon, game::type);
    if (GetTickCount64() - stage.begin < 1500 && stage_types.contains(type)) return nullptr;
    for (auto& mark : stage.marks) {
        if (mark.toon) continue;
        mark.toon = toon;
        mark.uid = at<uint64_t>(toon, game::uid);
        stage_types.insert(type);
        if (std::all_of(stage.marks.begin(), stage.marks.end(), [](const Mark& m) { return m.toon != nullptr; })) stage.cast_done = GetTickCount64();
        return &mark;
    }
    return nullptr;
}
void stage_place(void* toon, const Mark& mark) {
    const float t = float(stage_time()) - stage.seconds, yaw = mark.yaw + mark.turn * t;
    V3 p = mark.at;
    if (std::abs(mark.turn) > 1e-3f) {
        p.x += mark.speed * (std::cos(mark.yaw) - std::cos(yaw)) / mark.turn;
        p.z += mark.speed * (std::sin(yaw) - std::sin(mark.yaw)) / mark.turn;
    } else {
        p.x += mark.speed * std::sin(mark.yaw) * t;
        p.z += mark.speed * std::cos(mark.yaw) * t;
    }
    p.y = terrain_height(p);
    at<V3>(toon, game::position) = p;
    float* const q = &at<float>(toon, game::rotation);
    q[0] = q[2] = 0;
    q[1] = std::sin(yaw / 2);
    q[3] = std::cos(yaw / 2);
}
// Counts riders in view that stand in each other, to compare builds.
void stage_spacing() {
    static uint64_t next = 0;
    const auto now = GetTickCount64();
    if (now < next || stage_on) return;
    next = now + 2000;
    std::vector<std::pair<V3, V3>> seen;  // walking line, drawn place
    for (const auto& [toon, ride] : rides)
        if (ride.mounted && ride.motion.started && now - ride.seen < 200 && at<uint8_t>(toon, game::detailed) && at<uint8_t>(toon, game::visible)) seen.emplace_back(position_of(toon), ride.motion.last);
    size_t before = 0, after = 0;
    for (size_t i = 0; i < seen.size(); ++i)
        for (size_t k = i + 1; k < seen.size(); ++k) {
            before += flat_distance(&seen[i].first.x, &seen[k].first.x) < 1.6f;
            after += flat_distance(&seen[i].second.x, &seen[k].second.x) < 1.6f;
        }
    log("info", "Spacing: " + std::to_string(seen.size()) + " riders in view, pairs in each other " + std::to_string(before) + " on the line, " + std::to_string(after) + " as drawn");
}
void stage_hide(void* toon) {
    if (flat_distance(&at<float>(toon, game::position), &stage.focus.x) > stage.hide) return;
    at<float>(toon, game::position + 4) = -500;  // takes the name along, the next update puts the character back
    void* const actor = at<void*>(toon, game::actor);
    void* const mount = at<void*>(toon, game::mount);
    for (void* const skeleton : {actor ? skeleton_of(at<void*>(actor, 0)) : nullptr, mount ? skeleton_of(at<void*>(mount, game::type_model)) : nullptr})
        if (skeleton) place_skeleton(skeleton, place(M3{}, {0, -500, 0}, 0.001f));
}
// True when the stage has moved this character.
bool stage_update(void* toon, Ride& ride, const Sample& s, float dt) {
    Mark* mark = stage_mark(toon);
    if (!mark) mark = stage_cast(toon, s);
    if (!mark || !stage.cast_done) return false;
    if (!std::exchange(mark->started, true)) {
        if (at<void*>(toon, game::mount)) reinterpret_cast<RemoveMount>(image + game::remove_mount)(toon);
        ride.seat = mark->seat;
        ride.mounted = true;
        ride.motion = {};
    }
    stage_place(toon, *mark);
    update_in_saddle(toon, dt, *mark->seat);
    stage_place(toon, *mark);
    if (stage.tamed >= 0 && !stage.cloud && mark == &stage.marks[size_t(stage.tamed)] && stage_time() > stage.seconds - 0.45) {
        stage.cloud = true;
        spawn(tame_file, at<void*>(toon, game::shard), position_of(toon) + V3{0, 0.5f, 0});
    }
    pose_ride(toon, ride, dt);
    return true;
}

void stage_end() {
    stage_camera_off();
    stage_on = false;
    stage = {};
    stage_types.clear();
}
V3 v3_from(const Json& row) { return {row.at(0).get<float>(), row.at(1).get<float>(), row.at(2).get<float>()}; }
// Runs between two frames.
void stage_frame() {
    static wchar_t path[512]{};
    static int64_t last = 0;
    static uint64_t next = 0;
    if (!path[0] && !GetEnvironmentVariableW(L"MOUNTS_LAB_STAGE", path, 511)) return;
    if (!world_open || !hooked) return;
    stage_spacing();
    const auto now = GetTickCount64();
    if (stage_grabs >= 0) {
        std::ofstream(stage.picture + ".done") << stage_grabs.exchange(-1) << " pictures, " << stage.marks.size() << " riders";
        stage_end();
    } else if (stage_on && stage.cast_done && stage_time() >= stage.seconds) {
        stage_grabs = 0;
    } else if (stage_on && !stage.cast_done && now - stage.begin > 12000) {
        const auto cast = std::count_if(stage.marks.begin(), stage.marks.end(), [](const Mark& m) { return m.toon != nullptr; });
        std::ofstream(stage.picture + ".done") << "error: only " << cast << " of " << stage.marks.size() << " riders in view";
        stage_end();
    }
    if (stage_on || now < next) return;
    next = now + 50;
    std::ifstream in(path);
    if (!in) return;
    const auto input = Json::parse(in, nullptr, false);
    if (input.is_discarded() || input.at("id").get<int64_t>() == last) return;
    last = input.at("id").get<int64_t>();
    Stage wanted;
    wanted.id = last;
    wanted.eye = v3_from(input.at("eye"));
    wanted.focus = v3_from(input.at("focus"));
    // Heights are above the ground.
    wanted.eye.y += terrain_height(wanted.eye);
    wanted.focus.y += terrain_height(wanted.focus);
    wanted.fov = input.value("fov", 0.f);
    wanted.seconds = input.value("seconds", 3.f);
    wanted.hide = input.value("hide", 60.f);
    wanted.tamed = input.value("tamed", -1);
    wanted.picture = input.at("picture").get<std::string>();
    for (const auto& row : input.at("riders")) {
        Mark mark;
        mark.seat = find_seat(row.at("animal").get<std::string>());
        if (!mark.seat) throw std::runtime_error("The stage knows no " + row.at("animal").get<std::string>());
        mark.at = {row.at("x").get<float>(), 0, row.at("z").get<float>()};
        mark.yaw = row.at("yaw").get<float>();
        mark.speed = row.value("speed", 7.f);
        mark.turn = row.value("turn", 0.f);
        wanted.marks.push_back(mark);
    }
    if (!original_clear) {
        auto& slot = *reinterpret_cast<Clear*>(image + 0x1c522c8);
        if (!slot) throw std::runtime_error("The game has no glClear yet");
        original_clear = slot;
        slot = &stage_clear;
    }
    stage = std::move(wanted);
    stage.begin = now;
    if (stage.marks.empty()) stage.cast_done = now;
    stage_camera_on();
    camera_x = stage.eye.x;
    camera_y = stage.eye.y;
    camera_z = stage.eye.z;
    stage_on = true;
    log("info", "Stage " + std::to_string(last) + " with " + std::to_string(stage.marks.size()) + " riders");
}
