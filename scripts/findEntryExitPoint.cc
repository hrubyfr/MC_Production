// Find where the primary particle of every event crosses the surface of the
// WCTE detector, modelled as a 16-sided prism centred at the origin.
//
//  - vertical (prism) axis: y
//  - cross-section (16-gon) lies in the x-z plane
//  - one side face is perpendicular to the beam axis z
//
// Input : the AllSecondaries step tree (one row per G4 step, lengths in cm).
// Output: a TTree "EntryExit" with one entry per event ID.

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <string>

#include <CLI/CLI.hpp>

#include <TFile.h>
#include <TTree.h>

// Geometry constants in mm (as in the WCSim geometry).
constexpr double WCTE_PRISM_HEIGHT_MM = 2714.235;          // full height along y
constexpr double WCTE_PRISM_APOTHEM_MM = 3075.926 / 2.0;   // centre-to-face distance
constexpr int WCTE_PRISM_SIDES = 16;
constexpr double MM_TO_CM = 0.1;

struct Vec3 {
    double x, y, z;
};

Vec3 lerp(const Vec3& a, const Vec3& b, double t) {
    return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
}

// Convex prism described by half-spaces n_i . p <= d_i.
// Faces 0..15 are the sides (face 0 has outward normal +z, face k is rotated by
// k*2pi/16 towards +x), face 16 is the top (y = +h), face 17 the bottom (y = -h).
struct Prism {
    static constexpr int N_FACES = WCTE_PRISM_SIDES + 2;
    static constexpr int FACE_TOP = WCTE_PRISM_SIDES;
    static constexpr int FACE_BOTTOM = WCTE_PRISM_SIDES + 1;

    std::array<Vec3, N_FACES> normal{};
    std::array<double, N_FACES> offset{};
    double eps;  // distance tolerance [cm]

    explicit Prism(double apothem_cm, double half_height_cm, double eps_cm = 1e-3)
        : eps(eps_cm) {
        for (int k = 0; k < WCTE_PRISM_SIDES; ++k) {
            const double theta = 2.0 * M_PI * k / WCTE_PRISM_SIDES;
            normal[k] = {std::sin(theta), 0.0, std::cos(theta)};
            offset[k] = apothem_cm;
        }
        normal[FACE_TOP] = {0.0, 1.0, 0.0};
        offset[FACE_TOP] = half_height_cm;
        normal[FACE_BOTTOM] = {0.0, -1.0, 0.0};
        offset[FACE_BOTTOM] = half_height_cm;
    }

    // Signed distance to the surface of face i; > 0 means on the inner side.
    double inner_distance(int i, const Vec3& p) const {
        return offset[i] - (normal[i].x * p.x + normal[i].y * p.y + normal[i].z * p.z);
    }

    // Smallest inner distance over all faces: > 0 inside, < 0 outside, ~0 on surface.
    double min_inner_distance(const Vec3& p) const {
        double m = std::numeric_limits<double>::infinity();
        for (int i = 0; i < N_FACES; ++i) m = std::min(m, inner_distance(i, p));
        return m;
    }

    // Inside, with points on the surface (within eps) counted as inside.
    bool contains(const Vec3& p) const { return min_inner_distance(p) >= -eps; }
    bool on_surface(const Vec3& p) const { return std::abs(min_inner_distance(p)) <= eps; }

    // Cyrus-Beck clipping of the segment p0 -> p1, parametrised as p(t), t in [0,1].
    // Returns true if the segment overlaps the prism; [t_in, t_out] is then the part
    // inside, and face_in / face_out the faces through which it enters / leaves
    // (-1 if the segment does not cross a face at that end).
    bool clip(const Vec3& p0, const Vec3& p1, double& t_in, double& t_out, int& face_in,
              int& face_out) const {
        const Vec3 d{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
        const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        double t_enter = -std::numeric_limits<double>::infinity();
        double t_leave = std::numeric_limits<double>::infinity();
        face_in = -1;
        face_out = -1;

        for (int i = 0; i < N_FACES; ++i) {
            const double num = inner_distance(i, p0);
            const double den = normal[i].x * d.x + normal[i].y * d.y + normal[i].z * d.z;
            if (std::abs(den) <= 1e-12 * std::max(len, 1.0)) {
                // Parallel to this face: either always on its inner side or never.
                if (num < -eps) return false;
                continue;
            }
            const double t = num / den;
            if (den > 0) {  // moving towards the outside of this face
                if (t < t_leave) { t_leave = t; face_out = i; }
            } else {        // moving towards the inside of this face
                if (t > t_enter) { t_enter = t; face_in = i; }
            }
        }

        t_in = std::max(t_enter, 0.0);
        t_out = std::min(t_leave, 1.0);
        const double t_tol = len > 0 ? eps / len : 0.0;
        if (t_in > t_out + t_tol) return false;
        if (t_in > t_out) t_in = t_out;
        return true;
    }
};

struct Point {
    float x = 0, y = 0, z = 0, t = 0;
    int face = -1;
};

struct EventResult {
    int pdg = 0;
    int primary_trk = -1;
    int n_crossings = 0;

    bool has_entry = false;
    bool has_exit = false;
    int entry_step = std::numeric_limits<int>::max();
    int exit_step = std::numeric_limits<int>::min();
    Point entry, exit;

    int first_step = std::numeric_limits<int>::max();
    int last_step = std::numeric_limits<int>::min();
    Point start, end;  // fallbacks: track start and end positions
};

// Crossings found in a single step.
struct StepCrossings {
    bool entry = false, exit = false;
    double t_entry = 0, t_exit = 0;
    int face_entry = -1, face_exit = -1;
};

StepCrossings find_crossings(const Prism& prism, const Vec3& p0, const Vec3& p1,
                             bool first_step_of_track) {
    StepCrossings c;
    double t_in, t_out;
    int face_in, face_out;
    if (!prism.clip(p0, p1, t_in, t_out, face_in, face_out)) return c;

    const bool in0 = prism.contains(p0);
    const bool in1 = prism.contains(p1);

    if (!in0) {
        c.entry = true;
        c.t_entry = t_in;
        c.face_entry = face_in;
    } else if (first_step_of_track && prism.on_surface(p0)) {
        // Track created on the surface and moving inwards (e.g. beam particle
        // generated on the upstream face): count its start as the entry point.
        // "Inwards" = the step ends deeper inside than it starts; this also works
        // for Geant4's very short first steps (a few um) off the surface.
        if (prism.min_inner_distance(p1) > prism.min_inner_distance(p0)) {
            c.entry = true;
            c.t_entry = 0.0;
            c.face_entry = face_in;
            // face_in may be -1 when p0 sits exactly on the face; find it.
            if (c.face_entry < 0) {
                for (int i = 0; i < Prism::N_FACES; ++i)
                    if (std::abs(prism.inner_distance(i, p0)) <= prism.eps) { c.face_entry = i; break; }
            }
        }
    }
    if (!in1) {
        c.exit = true;
        c.t_exit = t_out;
        c.face_exit = face_out;
    }
    return c;
}

// ---------------------------------------------------------------------------
// Self-test of the geometry code on synthetic segments.
int run_selftest(const Prism& prism) {
    const double a = WCTE_PRISM_APOTHEM_MM * MM_TO_CM;
    const double h = 0.5 * WCTE_PRISM_HEIGHT_MM * MM_TO_CM;
    // Vertex (circumscribed) radius of the 16-gon.
    const double r_vertex = a / std::cos(M_PI / WCTE_PRISM_SIDES);
    int failures = 0;

    auto check = [&](const char* name, bool ok) {
        std::cout << (ok ? "[ OK ] " : "[FAIL] ") << name << '\n';
        if (!ok) ++failures;
    };
    auto near = [](double x, double y, double tol = 1e-6) { return std::abs(x - y) <= tol; };

    {   // Along the z axis through the whole detector.
        const Vec3 p0{0, 0, -500}, p1{0, 0, 500};
        auto c = find_crossings(prism, p0, p1, true);
        const Vec3 e = lerp(p0, p1, c.t_entry), x = lerp(p0, p1, c.t_exit);
        check("z axis: entry at z=-a through face 8",
              c.entry && near(e.z, -a) && c.face_entry == 8);
        check("z axis: exit at z=+a through face 0",
              c.exit && near(x.z, a) && c.face_exit == 0);
    }
    {   // Along the x axis: faces 4 (+x) and 12 (-x).
        const Vec3 p0{-500, 10, 0}, p1{500, 10, 0};
        auto c = find_crossings(prism, p0, p1, true);
        check("x axis: entry/exit at x=-/+a, faces 12/4",
              c.entry && c.exit && near(lerp(p0, p1, c.t_entry).x, -a) &&
                  near(lerp(p0, p1, c.t_exit).x, a) && c.face_entry == 12 && c.face_exit == 4);
    }
    {   // Through a vertex direction (angle pi/16 from +z): leaves at the vertex radius.
        const double phi = M_PI / WCTE_PRISM_SIDES;
        const Vec3 p0{0, 0, 0}, p1{500 * std::sin(phi), 0, 500 * std::cos(phi)};
        auto c = find_crossings(prism, p0, p1, false);
        const Vec3 x = lerp(p0, p1, c.t_exit);
        check("vertex direction: no entry, exit at vertex radius",
              !c.entry && c.exit && near(std::hypot(x.x, x.z), r_vertex, 1e-6));
    }
    {   // Vertical: top and bottom caps.
        const Vec3 p0{20, 300, -30}, p1{20, -300, -30};
        auto c = find_crossings(prism, p0, p1, false);
        check("vertical: entry through top, exit through bottom",
              c.entry && c.exit && c.face_entry == Prism::FACE_TOP &&
                  c.face_exit == Prism::FACE_BOTTOM &&
                  near(lerp(p0, p1, c.t_entry).y, h) && near(lerp(p0, p1, c.t_exit).y, -h));
    }
    {   // Completely outside, parallel to a face.
        auto c = find_crossings(prism, {-500, 0, a + 1}, {500, 0, a + 1}, false);
        check("parallel outside face: no crossing", !c.entry && !c.exit);
    }
    {   // Completely inside.
        auto c = find_crossings(prism, {0, 0, 0}, {10, 10, 10}, false);
        check("inside step: no crossing", !c.entry && !c.exit);
    }
    {   // Starts inside, stops inside after entry-less path; ends outside -> exit only.
        auto c = find_crossings(prism, {0, 0, 0}, {0, 0, 200}, false);
        check("start inside, end outside: exit only", !c.entry && c.exit);
    }
    {   // Starts outside, ends inside -> entry only.
        auto c = find_crossings(prism, {0, 0, -200}, {0, 0, 0}, false);
        check("start outside, end inside: entry only", c.entry && !c.exit);
    }
    {   // Corner clip: a chord that clips one corner of the 16-gon.
        const double phi = M_PI / WCTE_PRISM_SIDES;
        const Vec3 v{r_vertex * std::sin(phi), 0, r_vertex * std::cos(phi)};
        // Line perpendicular to the vertex direction, 1 cm inside the vertex.
        const Vec3 u{std::cos(phi), 0, -std::sin(phi)};
        const Vec3 c0{v.x - std::sin(phi), 0, v.z - std::cos(phi)};
        const Vec3 p0{c0.x - 50 * u.x, 0, c0.z - 50 * u.z}, p1{c0.x + 50 * u.x, 0, c0.z + 50 * u.z};
        auto c = find_crossings(prism, p0, p1, false);
        check("corner clip: entry and exit in the same step",
              c.entry && c.exit && c.t_entry < c.t_exit && c.face_entry != c.face_exit &&
                  prism.on_surface(lerp(p0, p1, c.t_entry)) &&
                  prism.on_surface(lerp(p0, p1, c.t_exit)));
    }
    {   // Track generated on the upstream face, moving inwards.
        auto c = find_crossings(prism, {-2, -39, -a}, {-2, -39, -a + 6.5}, true);
        check("start on surface moving in (first step): entry at start, face 8",
              c.entry && c.t_entry == 0.0 && c.face_entry == 8 && !c.exit);
        auto c2 = find_crossings(prism, {-2, -39, -a}, {-2, -39, -a + 6.5}, false);
        check("start on surface moving in (not first step): no entry", !c2.entry);
        // Real case (evt 1733): first step is only ~9 um long, shorter than eps.
        auto c3 = find_crossings(prism, {0.39, -41.4, -153.7960}, {0.39, -41.4, -153.7951}, true);
        check("start on surface, tiny first step: entry at start", c3.entry && c3.face_entry == 8);
        // Starting on the surface and moving along it / outwards is not an entry.
        auto c4 = find_crossings(prism, {0, 0, -a}, {5, 0, -a}, true);
        auto c5 = find_crossings(prism, {0, 0, -a}, {0, 0, -a - 5}, true);
        check("start on surface moving along/out: no entry", !c4.entry && !c5.entry && c5.exit);
    }
    {   // Geant4-style: step ends exactly on the surface, next step leaves.
        auto c1 = find_crossings(prism, {0, 0, a - 5}, {0, 0, a}, false);
        auto c2 = find_crossings(prism, {0, 0, a}, {0, 0, a + 5}, false);
        check("boundary-limited steps: exactly one exit",
              !c1.exit && !c1.entry && c2.exit && !c2.entry && c2.t_exit == 0.0);
        auto c3 = find_crossings(prism, {0, 0, -a - 5}, {0, 0, -a}, false);
        auto c4 = find_crossings(prism, {0, 0, -a}, {0, 0, -a + 5}, false);
        check("boundary-limited steps: exactly one entry",
              c3.entry && !c3.exit && !c4.entry && !c4.exit);
    }

    std::cout << (failures ? "Self-test FAILED: " : "Self-test passed: ") << failures
              << " failure(s)\n";
    return failures ? 1 : 0;
}

// ---------------------------------------------------------------------------
int main(int argc, char** argv) {
    CLI::App app{"Find where the primary particle enters and exits the WCTE 16-gon prism"};
    std::string input_file;
    std::string output_file;
    std::string tree_name = "AllSecondaries";
    bool verbose = false;
    bool selftest = false;

    app.add_option("input", input_file, "Input ROOT file with the step tree")
        ->check(CLI::ExistingFile);
    app.add_option("-o,--output", output_file,
                   "Output ROOT file (default: <input stem>_entryexit.root next to the input)");
    app.add_option("-t,--tree", tree_name, "Name of the step tree")->default_val(tree_name);
    app.add_flag("-v,--verbose", verbose, "Print every crossing found");
    app.add_flag("--selftest", selftest, "Run the geometry self-test and exit");
    CLI11_PARSE(app, argc, argv);

    const Prism prism(WCTE_PRISM_APOTHEM_MM * MM_TO_CM, 0.5 * WCTE_PRISM_HEIGHT_MM * MM_TO_CM);

    if (selftest) return run_selftest(prism);
    if (input_file.empty()) {
        std::cerr << "An input file is required (or use --selftest)\n";
        return 1;
    }
    if (output_file.empty()) {
        const std::filesystem::path in(input_file);
        output_file = (in.parent_path() / (in.stem().string() + "_entryexit.root")).string();
    }

    TFile input_root(input_file.c_str(), "READ");
    if (input_root.IsZombie()) {
        std::cerr << "Cannot open " << input_file << '\n';
        return 1;
    }
    TTree* tree = nullptr;
    input_root.GetObject(tree_name.c_str(), tree);
    if (!tree) {
        std::cerr << tree_name << " not found in " << input_file << '\n';
        return 1;
    }

    Int_t evt, trk, parent, pdg, step;
    Float_t x_cm, y_cm, z_cm, t_ns;
    Float_t post_x_cm, post_y_cm, post_z_cm, post_t_ns;

    tree->SetBranchStatus("*", false);
    for (const char* b : {"evt", "trk", "parent", "pdg", "step", "x_cm", "y_cm", "z_cm", "t_ns",
                          "post_x_cm", "post_y_cm", "post_z_cm", "post_t_ns"})
        tree->SetBranchStatus(b, true);
    tree->SetBranchAddress("evt", &evt);
    tree->SetBranchAddress("trk", &trk);
    tree->SetBranchAddress("parent", &parent);
    tree->SetBranchAddress("pdg", &pdg);
    tree->SetBranchAddress("step", &step);
    tree->SetBranchAddress("x_cm", &x_cm);
    tree->SetBranchAddress("y_cm", &y_cm);
    tree->SetBranchAddress("z_cm", &z_cm);
    tree->SetBranchAddress("t_ns", &t_ns);
    tree->SetBranchAddress("post_x_cm", &post_x_cm);
    tree->SetBranchAddress("post_y_cm", &post_y_cm);
    tree->SetBranchAddress("post_z_cm", &post_z_cm);
    tree->SetBranchAddress("post_t_ns", &post_t_ns);

    std::map<int, EventResult> events;
    long long n_extra_primary_rows = 0;
    const Long64_t n_entries = tree->GetEntries();
    const Long64_t report_every = std::max<Long64_t>(n_entries / 20, 1);

    for (Long64_t i = 0; i < n_entries; ++i) {
        if (i % report_every == 0)
            std::cout << "Processing entry " << i << " / " << n_entries << '\r' << std::flush;
        if (tree->GetEntry(i) <= 0) continue;
        if (parent != 0) continue;  // primary particle only

        EventResult& ev = events[evt];
        if (ev.primary_trk < 0) {
            ev.primary_trk = trk;
            ev.pdg = pdg;
        } else if (trk != ev.primary_trk) {
            ++n_extra_primary_rows;  // more than one primary in this event: use the first
            continue;
        }

        const Vec3 p0{x_cm, y_cm, z_cm}, p1{post_x_cm, post_y_cm, post_z_cm};

        if (step < ev.first_step) {
            ev.first_step = step;
            ev.start = {x_cm, y_cm, z_cm, t_ns, -1};
        }
        if (step > ev.last_step) {
            ev.last_step = step;
            ev.end = {post_x_cm, post_y_cm, post_z_cm, post_t_ns, -1};
        }

        const StepCrossings c = find_crossings(prism, p0, p1, step == 1);
        auto make_point = [&](double t, int face) {
            const Vec3 p = lerp(p0, p1, t);
            return Point{static_cast<float>(p.x), static_cast<float>(p.y),
                         static_cast<float>(p.z),
                         static_cast<float>(t_ns + t * (post_t_ns - t_ns)), face};
        };

        if (c.entry) {
            ++ev.n_crossings;
            if (step < ev.entry_step) {
                ev.entry_step = step;
                ev.has_entry = true;
                ev.entry = make_point(c.t_entry, c.face_entry);
            }
        }
        if (c.exit) {
            ++ev.n_crossings;
            if (step > ev.exit_step) {
                ev.exit_step = step;
                ev.has_exit = true;
                ev.exit = make_point(c.t_exit, c.face_exit);
            }
        }
        if (verbose && (c.entry || c.exit)) {
            std::cout << "evt " << evt << " trk " << trk << " step " << step
                      << (c.entry ? " ENTRY" : "") << (c.exit ? " EXIT" : "") << '\n';
        }
    }
    std::cout << '\n';

    TFile output_root(output_file.c_str(), "RECREATE");
    if (output_root.IsZombie()) {
        std::cerr << "Cannot create " << output_file << '\n';
        return 1;
    }
    TTree out("EntryExit", "Primary entry/exit points on the WCTE 16-gon prism (cm, ns)");

    Int_t o_evt, o_pdg, o_entry_face, o_exit_face, o_n_crossings;
    Bool_t o_has_entry, o_has_exit;
    Float_t o_entry_x, o_entry_y, o_entry_z, o_entry_t;
    Float_t o_exit_x, o_exit_y, o_exit_z, o_exit_t;

    out.Branch("evt", &o_evt, "evt/I");
    out.Branch("pdg", &o_pdg, "pdg/I");
    out.Branch("has_entry", &o_has_entry, "has_entry/O");
    out.Branch("has_exit", &o_has_exit, "has_exit/O");
    out.Branch("entry_x_cm", &o_entry_x, "entry_x_cm/F");
    out.Branch("entry_y_cm", &o_entry_y, "entry_y_cm/F");
    out.Branch("entry_z_cm", &o_entry_z, "entry_z_cm/F");
    out.Branch("entry_t_ns", &o_entry_t, "entry_t_ns/F");
    out.Branch("exit_x_cm", &o_exit_x, "exit_x_cm/F");
    out.Branch("exit_y_cm", &o_exit_y, "exit_y_cm/F");
    out.Branch("exit_z_cm", &o_exit_z, "exit_z_cm/F");
    out.Branch("exit_t_ns", &o_exit_t, "exit_t_ns/F");
    out.Branch("entry_face", &o_entry_face, "entry_face/I");
    out.Branch("exit_face", &o_exit_face, "exit_face/I");
    out.Branch("n_crossings", &o_n_crossings, "n_crossings/I");

    long long n_entry = 0, n_exit = 0, n_none = 0;
    for (const auto& [id, ev] : events) {
        const Point& en = ev.has_entry ? ev.entry : ev.start;
        const Point& ex = ev.has_exit ? ev.exit : ev.end;
        o_evt = id;
        o_pdg = ev.pdg;
        o_has_entry = ev.has_entry;
        o_has_exit = ev.has_exit;
        o_entry_x = en.x; o_entry_y = en.y; o_entry_z = en.z; o_entry_t = en.t;
        o_exit_x = ex.x;  o_exit_y = ex.y;  o_exit_z = ex.z;  o_exit_t = ex.t;
        o_entry_face = ev.has_entry ? ev.entry.face : -1;
        o_exit_face = ev.has_exit ? ev.exit.face : -1;
        o_n_crossings = ev.n_crossings;
        out.Fill();

        n_entry += ev.has_entry;
        n_exit += ev.has_exit;
        n_none += (ev.n_crossings == 0);
    }
    out.Write();
    output_root.Close();

    std::cout << "Events:              " << events.size() << '\n'
              << "  with entry:        " << n_entry << '\n'
              << "  with exit:         " << n_exit << '\n'
              << "  without crossings: " << n_none << '\n';
    if (n_extra_primary_rows > 0)
        std::cout << "Warning: skipped " << n_extra_primary_rows
                  << " rows from additional primary tracks (parent==0, not the first trk)\n";
    std::cout << "Wrote " << output_file << '\n';
    return 0;
}
