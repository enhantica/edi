// SPDX-License-Identifier: BSD-3-Clause
// Reading Jana2006 and Jana2020 powder jobs: short lines, unknown settings and the setting of the
// space group. The key names and the record columns are those of the jobs in the Jana2006
// Cookbook's examples (https://jana.fzu.cz/workshops/cookbook.zip) and of the Jana98 and Jana2000
// manuals.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_import.hpp"

namespace fs = std::filesystem;

namespace {

// A folder of its own for each use, removed at the end.
struct Folder {
    fs::path path =
        fs::temp_directory_path() / ("edi-jana-" + std::to_string(std::random_device{}()) +
                                     std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

struct Job {
    std::string cell = "5 5 5 90 90 90";
    std::string group = "spgroup P1 1 1\nlattice P\nsymmetry x y z\n";
    std::string crystal;   // more lines of the .m50
    std::string commands;  // more commands for the fit
    std::string atoms =
        "Si1       1  1     1.000000 0.125000 0.250000 0.375000\n" + std::string(kAdp);
    int count = 1;
    std::string profile =
        "bckgtype 1 bckgnum 1 manbckg 0 asymm 0\nproffun 3 strain 0 cutoff 8\nskipfrdl 0\n";
    std::string blocks;   // more parameter blocks of the .m41
    std::string pattern;  // more header lines of the .m90
    std::string method = "2";
    std::string points = " 20. 10. 3.\n 30. 11. 3.\n 40. 12. 3.\n 50. 10. 3.\n";
    static constexpr const char* kAdp =
        " 0.005000 0.000000 0.000000 0.000000 0.000000 0.000000      0000000000\n";
};

struct Read {
    std::string error;
    std::vector<std::string> notes;  // without the one on the scale, which every job gets
    edi::Project project = edi::empty_project("none", {});
};

Read read(const Job& job) {
    const Folder made;
    const fs::path& folder = made.path;
    const auto write = [&](const char* name, const std::string& text) {
        std::ofstream(folder / name) << text;
    };
    write("job.m50",
          "Version Jana2006\ntitle\ncell " + job.cell + "\nesdcell 0 0 0 0 0 0\n" + job.group +
              "unitsnumb 1\nchemform Si\nformtab -62\natom Si atradius 1.11 color 240200160\natom "
              "Ge\n" +
              job.crystal +
              "roundmethod 1\nend\ncontour\nend contour\nfourier\n  maptype 6\nend fourier\n" +
              "refine\n  cycles 50 nlebail 51 damp 0.8\n" + job.commands + "end refine\n");
    const std::string zeros =
        " 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000      000000\n";
    write("job.m40",
          "    " + std::to_string(job.count) + "    0    0    0\n 1.000000" + zeros.substr(9) +
              zeros + zeros + zeros + job.atoms +
              "----------------------------   s.u. block   ----------------------------\n");
    write("job.m41",
          job.profile +
              "end\n# Shift parameters - zero, sycos, sysin\n 0.000000 0.000000 0.000000\n" +
              "# Background parameters\n 10.00000\n# Gaussian parameters - U,V,W,P\n" +
              " 0.000000 0.000000 10.00000 0.000000\n# Lorentzian parameters - X,Xe,Y,Ye\n" +
              " 1.000000 0.000000 0.000000 0.000000\n" + job.blocks);
    write("job.m90", "datblock Block1\nnref 4\nradtype 1 dattype 2 pwdmethod " + job.method +
                         "\nlambda 1.5406\n" + job.pattern +
                         "datcolltemp 293\nend\nData Block1\n" + job.points);
    Read out;
    try {
        out.project =
            edi::import_project((folder / "job.m50").string(), [&](const std::string& note) {
                if (note.find("scale") == std::string::npos) out.notes.push_back(note);
            });
    } catch (const edi::IoError& error) {
        out.error = error.what();
    }
    return out;
}

bool holds(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a Jana atom line that ends too soon is refused by the atom and the value") {
    const std::string line = "Si1       1  1     1.000000 0.125000 0.250000 0.375000";
    INFO(
        "Jana reads each value from its own columns, so a shorter line has lost the values after "
        "its end");
    for (const auto& [length, value] :
         {std::pair{18, " ai"}, {27, " x"}, {36, " y"}, {45, " z"}}) {
        Job job;
        job.atoms = line.substr(0, static_cast<std::size_t>(length)) + "\n" + Job::kAdp;
        CAPTURE(length);
        const Read out = read(job);
        CHECK(holds(out.error, "job.m40:6: "));
        CHECK(holds(out.error, "Si1 has no" + std::string(value)));
    }
    CHECK(read({}).error.empty());
}

TEST_CASE("a tab at the end of a Jana parameter line is no value") {
    Job job;
    job.atoms = "Si1       1  1     1.000000 0.125000 0.250000 0.375000\n 0.005000\t\n";
    INFO("the one displacement value is read as it is written");
    const Read out = read(job);
    REQUIRE(out.error.empty());
    CHECK(out.project.structures.front()->atom_sites.front()->adp_iso.value.get() == 0.005);
}

TEST_CASE("a Jana setting that is not known is named and the job loads") {
    Job job;
    job.crystal = "zzcrystal 3\n";
    job.commands = "  zzcommand 4\n";
    job.profile += "zzregion 25 50\nzzregion 60.5 61\n";
    job.pattern = "zzpattern 6\n";
    INFO("each file's unknown settings are named once, with their values, and nothing is refused");
    const Read out = read(job);
    REQUIRE(out.error.empty());
    REQUIRE(out.notes.size() == 3);
    CHECK(holds(out.notes[0], "job.m50"));
    CHECK(holds(out.notes[0], "zzcrystal 3, zzcommand 4."));
    CHECK(holds(out.notes[1], "job.m41"));
    CHECK(holds(out.notes[1], "zzregion 25 50, zzregion 60.5 61."));
    CHECK(holds(out.notes[2], "job.m90"));
    CHECK(holds(out.notes[2], "zzpattern 6."));
}

TEST_CASE("the settings Jana writes in every job give no note") {
    // The headers of the Cookbook's CaTeO3 and Ba5Co5 jobs, without the corrections edi refuses.
    Job job;
    job.profile =
        "bckgtype 1 bckgnum 1 manbckg 0 useinvx 0 wtlebail 1 uklebail 0 asymm 0 usehs 1\nrough 0 "
        "illum 0 focusBB 0\n"
        "proffun 3 splitprof 0 strain 0 partbroad 0 cutoff 8\nskipfrdl 0\n";
    job.commands = "  dolebail 0 fsquare 1 unstab 0.02 twmax 0.2 twdiff 0.2\n";
    job.blocks = "# Asymmetry parameters\n 0.000000\n";
    INFO("a job without corrections loads without a word");
    const Read out = read(job);
    CHECK(out.error.empty());
    CHECK(out.notes.empty());
}

TEST_CASE("Jana points without a standard uncertainty get Jana's own") {
    // I and sig(Iobs) as Jana2020 lists them in the .prf of a job whose .m90 has 0 for every
    // point: G1NACL in github.com/ImGiga/PPD, at 118.963 deg (105 counts, 10.247).
    Job job;
    job.points = " 20.  105.     0.\n 30.  105.    20.\n 40.    0.     0.\n 50.  105.     0.\n";
    INFO(
        "a zero uncertainty becomes sqrt(105) = 10.247, a given one stays, and a point of no "
        "counts is left out");
    const Read out = read(job);
    REQUIRE(out.error.empty());
    const auto& data = *out.project.experiments.front()->data;
    REQUIRE(data.axis() == std::vector<double>{20., 30., 50.});
    const std::vector<double>& su = data.intensity_meas_su;
    CHECK(std::abs(su[0] - 10.247) < 5e-4);
    CHECK(su[1] == 20.);
    CHECK(std::abs(su[2] - 10.247) < 5e-4);
    REQUIRE(out.notes.size() == 1);
    CHECK(holds(out.notes[0], "job.m90"));
    CHECK(holds(out.notes[0], "square root of the intensity, as Jana does: 2."));
    CHECK(holds(out.notes[0], "as their intensity is 0 too: 1."));
}

TEST_CASE("a Jana key with two values hides no key after it") {
    Job job;
    job.profile += "zzregion 18.4 18.6 absor 1 mir 1.8\n";
    INFO("the correction after an unknown key is still found and refused");
    CHECK(holds(read(job).error, "absorption correction (absor 1)"));
    job.profile = "zzflag asymm 1\n" + job.profile.substr(job.profile.find("proffun"));
    CHECK(holds(read(job).error, "asymmetry (asymm 1)"));
}

TEST_CASE("a Jana setting that changes the calculated pattern is refused") {
    Job job;
    INFO(
        "edi does not calculate these, so the pattern would not be Jana's; a block of zeros "
        "changes nothing");
    job.commands = "  cycles 100 dolebail 1\n";
    CHECK(holds(read(job).error, "Le Bail"));
    job.commands = "  iext 1 itypex 1 idistr 2 radius 0.01\n";
    CHECK(holds(read(job).error, "extinction correction (iext 1)"));
    job.commands.clear();
    job.blocks =
        "# Preferred orientation parameters - pref1,pref2\n 0.700000 0.000000                     "
        "            "
        "          10\n";
    CHECK(holds(read(job).error, "'Preferred orientation parameters - pref1,pref2'"));
    job.blocks = "# Zz parameters\n 0.000000\n 0.000000 0.300000\n";
    CHECK(holds(read(job).error, "'Zz parameters'"));
    job.blocks = "# Zz parameters\n 0.000000\n";
    const Read out = read(job);
    CHECK(out.error.empty());
    REQUIRE(out.notes.size() == 1);
    CHECK(holds(out.notes[0], "Zz parameters"));
}

TEST_CASE("a Jana job measured with a variable divergence slit is refused") {
    // The Cookbook's import wizard (p. 51) lists Debye-Scherrer, Bragg-Brentano with a fixed slit,
    // with a variable slit and unknown; its MnWO4 job, imported with the second (p. 181), holds
    // pwdmethod 2.
    INFO("a variable slit scales the intensities with the angle, which edi does not calculate");
    for (const char* method : {"0", "1", "2"}) {
        Job job;
        job.method = method;
        const Read out = read(job);
        CHECK(out.error.empty());
        CHECK(out.notes.empty());
    }
    for (const char* method : {"3", "4"}) {
        Job job;
        job.method = method;
        const Read out = read(job);
        CHECK(holds(out.error, "job.m90:3: "));
        CHECK(holds(out.error, "pwdmethod " + std::string(method)));
    }
}

TEST_CASE("a Jana preferred orientation that is fixed at 1 is no reason to refuse") {
    // March-Dollase: (r^2 cos^2 a + sin^2 a / r)^(-3/2) is 1 at r = 1 for every angle a.
    const std::string title =
        "# Preferred orientation parameters - pref1,pref2\n 1.000000 0.000000";
    const std::string gap(43, ' ');
    INFO("a March-Dollase value of 1 that no flag frees changes nothing; a free one may");
    Job job;
    job.blocks = title + gap + "00\n";
    const Read out = read(job);
    CHECK(out.error.empty());
    REQUIRE(out.notes.size() == 1);
    CHECK(holds(out.notes[0], "Preferred orientation"));
    job.blocks = title + gap + "10\n";
    CHECK(holds(read(job).error, "'Preferred orientation"));
    job.blocks = title + gap + "01\n";
    CHECK(holds(read(job).error, "'Preferred orientation"));
    job.blocks = "# Zz parameters\n 1.000000\n";
    CHECK(holds(read(job).error, "'Zz parameters'"));
}

namespace {

const char* const kP4nmmHalf =
    "symmetry x y z\nsymmetry -x+1/2 -y+1/2 z\nsymmetry -y+1/2 x z\nsymmetry y -x+1/2 z\n"
    "symmetry -x y+1/2 -z\nsymmetry x+1/2 -y -z\nsymmetry y+1/2 x+1/2 -z\nsymmetry -y -x -z\n";

Read with_group(const std::string& group, const std::string& cell = "5 5 5 90 90 90") {
    Job job;
    job.group = group;
    job.cell = cell;
    return read(job);
}

std::string setting(const Read& read) {
    if (!read.error.empty()) return read.error;
    const auto& group = read.project.structures.front()->space_group;
    return std::to_string(group.it_number.value_or(0)) + " " + group.name_h_m.value() + " " +
           group.coord_system_code.value();
}

}  // namespace

TEST_CASE("a Jana group with two origins is read at the origin of its symmetry lines") {
    // International Tables A, P 4/n m m (129): origin choice 2 has its centre of symmetry at the
    // origin, 2a at 3/4 1/4 0 and 2c at 1/4 1/4 z; origin choice 1 has them at 0 0 0 and 0 1/2 z.
    // A full 2-fold site has ai = 2/16.
    Job job;
    job.cell = "4 4 6 90 90 90";
    job.count = 2;
    job.group =
        "spgroup P4/nmm 129 4\nlattice P\n" + std::string(kP4nmmHalf) +
        // the inverses, in another order and spelling than the table's
        "symmetry y x z\nsymmetry 1/2-y 1/2-x z\nsymmetry 1/2-x y z\nsymmetry x 1/2-y z\n"
        "symmetry -y 1/2+x -z\nsymmetry 1/2+y -x -z\nsymmetry 1/2+x 1/2+y -z\nsymmetry -x -y -z\n";
    job.atoms = "Si1       1  1     0.125000 0.750000 0.250000 0.000000\n" +
                std::string(Job::kAdp) +
                "Ge1       2  1     0.125000 0.250000 0.250000 0.300000\n" + Job::kAdp;
    const auto check = [&](const std::string& code, const std::vector<std::string>& letters) {
        const Read out = read(job);
        INFO(
            "the symmetry lines choose the origin, and the sites get the letters and the "
            "occupancy of that table");
        CHECK(setting(out) == "129 P 4/n m m " + code);
        REQUIRE(out.project.structures.size() == 1);
        const auto& sites = out.project.structures.front()->atom_sites;
        for (std::size_t i = 0; i < 2; ++i) {
            CHECK(sites[i]->wyckoff_letter.value() == letters[i]);
            CHECK(std::abs(sites[i]->occupancy.value.get() - 1.) < 1e-9);
        }
    };
    check("2", {"a", "c"});
    // The older form: `centro` and one half of the operations.
    job.group = "spgroup P4/nmm 129 4\ncentro\nlattice P\n" + std::string(kP4nmmHalf);
    check("2", {"a", "c"});
    job.group =
        "spgroup P4/nmm 129 4\nlattice P\nsymmetry x y z\nsymmetry -x -y z\nsymmetry -y+1/2 x+1/2 "
        "z\n"
        "symmetry y+1/2 -x+1/2 z\nsymmetry -x+1/2 y+1/2 -z\nsymmetry x+1/2 -y+1/2 -z\nsymmetry y "
        "x -z\n"
        "symmetry -y -x -z\nsymmetry -x+1/2 -y+1/2 -z\nsymmetry x+1/2 y+1/2 -z\nsymmetry y -x -z\n"
        "symmetry -y x -z\nsymmetry x -y z\nsymmetry -x y z\nsymmetry -y+1/2 -x+1/2 z\nsymmetry "
        "y+1/2 x+1/2 z\n";
    job.atoms = "Si1       1  1     0.125000 0.000000 0.000000 0.000000\n" +
                std::string(Job::kAdp) +
                "Ge1       2  1     0.125000 0.000000 0.500000 0.300000\n" + Job::kAdp;
    check("1", {"a", "c"});
}

TEST_CASE("the space groups of jobs written by Jana are read") {
    // The records of the Cookbook's oxa, MnWO4, CaTeO3 and L9A jobs, and P21 as Jana writes it for
    // the b axis (4 22).
    INFO(
        "number, symbol and setting are those of International Tables A for the job's operations");
    const std::string mono = "5 6 7 90 100 90", ortho = "5 6 7 90 90 90";
    CHECK(setting(with_group("spgroup P21 4 22\nlattice P\nsymmetry x y z\nsymmetry -x y+1/2 -z\n",
                             mono)) == "4 P 1 21 1 b1");
    CHECK(setting(with_group(
              "spgroup P21/n 14 22\nlattice P\nsymmetry x y z\nsymmetry -x+1/2 y+1/2 -z+1/2\n"
              "symmetry -x -y -z\nsymmetry x+1/2 -y+1/2 z+1/2\n",
              mono)) == "14 P 1 21/n 1 b2");
    CHECK(
        setting(with_group("spgroup P2/c 13 22\nlattice P\nsymmetry x y z\nsymmetry -x y -z+1/2\n"
                           "symmetry -x -y -z\nsymmetry x -y z+1/2\n",
                           mono)) == "13 P 1 2/c 1 b1");
    CHECK(
        setting(with_group("spgroup P21cn 33 3\nlattice P\nsymmetry x y z\nsymmetry x+1/2 -y -z\n"
                           "symmetry x+1/2 y+1/2 -z+1/2\nsymmetry x -y+1/2 z+1/2\n",
                           ortho)) == "33 P 21 c n -cba");
    CHECK(
        setting(with_group("spgroup Pna21 33 3\nlattice P\nsymmetry x y z\nsymmetry -x -y z+1/2\n"
                           "symmetry x+1/2 -y+1/2 z\nsymmetry -x+1/2 y+1/2 z+1/2\n",
                           ortho)) == "33 P n a 21 abc");
    // The unique axis of a short monoclinic symbol comes from the operations too.
    CHECK(setting(with_group("spgroup P21 4 32\nlattice P\nsymmetry x y z\nsymmetry -x -y z+1/2\n",
                             "5 6 7 90 90 100")) == "4 P 1 1 21 c1");
}

TEST_CASE("a Jana symbol that names another setting than the symmetry lines gives a note") {
    // Group 62 with the axes c a b (International Tables A, table 4.3.2.1): P b n m, under the
    // symbol of P n m a.
    const std::string lines =
        " 62 3\nlattice P\nsymmetry x y z\nsymmetry x+1/2 -y+1/2 -z\nsymmetry -x -y "
        "z+1/2\nsymmetry -x+1/2 y+1/2 -z+1/2\n"
        "symmetry -x -y -z\nsymmetry -x+1/2 y+1/2 z\nsymmetry x y -z+1/2\nsymmetry x+1/2 -y+1/2 "
        "z+1/2\n";
    INFO("the operations decide the setting, and a note says when the symbol names another");
    const Read other = with_group("spgroup Pnma" + lines, "5 6 7 90 90 90");
    CHECK(setting(other).starts_with("62 P b n m"));
    REQUIRE(other.notes.size() == 1);
    CHECK(holds(other.notes[0], "job.m50 names the space group Pnma"));
    CHECK(holds(other.notes[0], "P b n m"));
    const Read same = with_group("spgroup Pbnm" + lines, "5 6 7 90 90 90");
    CHECK(setting(same) == setting(other));
    CHECK(same.notes.empty());
    // `P21` with 32 for the unique axis c is how Jana writes P 1 1 21, and `P21/n` how it writes P
    // 1 21/n 1.
    CHECK(with_group("spgroup P21 4 32\nlattice P\nsymmetry x y z\nsymmetry -x -y z+1/2\n",
                     "5 6 7 90 90 100")
              .notes.empty());
    const std::string mono =
        " 14 22\nlattice P\nsymmetry x y z\nsymmetry -x+1/2 y+1/2 -z+1/2\nsymmetry -x -y -z\n"
        "symmetry x+1/2 -y+1/2 z+1/2\n";
    CHECK(with_group("spgroup P21/n" + mono, "5 6 7 90 100 90").notes.empty());
    CHECK(with_group("spgroup P121/n1" + mono, "5 6 7 90 100 90").notes.empty());
    CHECK(with_group("spgroup P21/c" + mono, "5 6 7 90 100 90").notes.size() == 1);
}

TEST_CASE("a Jana symbol that is also the short form of another group is read by its number") {
    // International Tables A: P 3 1 2 is number 149; `P312` is number 151, P 31 1 2, without
    // its 1.
    const Read out = with_group(
        "spgroup P312 149 3\nlattice P\nsymmetry x y z\nsymmetry -y x-y z\nsymmetry -x+y -x z\n"
        "symmetry -y -x -z\nsymmetry -x+y y -z\nsymmetry x x-y -z\n",
        "5 5 7 90 90 120");
    INFO(
        "the number decides between the two, and one that does not belong to the symbol is "
        "refused");
    CHECK(setting(out).starts_with("149 P 3 1 2"));
    CHECK(out.notes.empty());
    CHECK(holds(with_group("spgroup P-1 1 1\nlattice P\nsymmetry x y z\n").error,
                "P-1 is not number 1"));
}

TEST_CASE("the centring of a Jana job is part of its space group") {
    const std::string mono = "5 6 7 90 100 90";
    INFO(
        "C given by its letter or its vector is the same group, and without the centring it is "
        "none");
    const std::string lines =
        "symmetry x y z\nsymmetry -x y -z\nsymmetry -x -y -z\nsymmetry x -y z\n";
    CHECK(setting(with_group("spgroup C2/m 12 22\nlattice C\n" + lines, mono)) ==
          "12 C 1 2/m 1 b1");
    CHECK(setting(with_group("spgroup C2/m 12 22\nlattice X\nlattvec 1/2 1/2 0\n" + lines,
                             mono)) == "12 C 1 2/m 1 b1");
    CHECK(holds(with_group("spgroup C2/m 12 22\nlattice P\n" + lines, mono).error,
                "job.m50:5: no setting of the space group C2/m"));
}

TEST_CASE("a Jana job whose operations no setting has is refused") {
    INFO(
        "edi has no setting to calculate with, so it says which symbol or line it could not read");
    // P 1 21/n 1 with its origin moved by 1/4 along b.
    CHECK(holds(
        with_group("spgroup P21/n 14 22\nlattice P\nsymmetry x y z\nsymmetry -x+1/2 y+1/2 -z+1/2\n"
                   "symmetry -x -y+1/2 -z\nsymmetry x+1/2 -y z+1/2\n",
                   "5 6 7 90 100 90")
            .error,
        "no setting of the space group P21/n"));
    CHECK(holds(with_group("spgroup P21/n 15 22\nlattice P\nsymmetry x y z\n").error,
                "P21/n is not number 15"));
    CHECK(holds(with_group("spgroup P4/nmm 129 4\n").error, "names several settings"));
    CHECK(holds(with_group("spgroup P1 1 1\nlattice P\nsymmetry x y\n").error, "job.m50:7: "));
    CHECK(holds(with_group("spgroup P1 1 1\nlattice P\nsymmetry x y q\n").error, "job.m50:7: "));
}

TEST_CASE("the structure of a job edi exports for Jana2020 is read back") {
    // Diamond at origin choice 2 of F d -3 m: 8a at 1/8 1/8 1/8.
    Read start = read({});
    REQUIRE(start.error.empty());
    auto& structure = *start.project.structures.front();
    edi::assign_space_group_setting(structure.space_group,
                                    *edi::space_group_setting_for_code(227, "2"), true);
    auto& site = *structure.atom_sites.front();
    site.fract_x.value = site.fract_y.value = site.fract_z.value = 0.125;
    site.wyckoff_letter = "a";
    site.occupancy.value = 1.;
    start.project.experiments.front()->experiment_type.radiation_probe =
        edi::RadiationProbeEnum::NEUTRON;
    start.project.experiments.front()->linked_structures.front()->scale.free = true;
    const Folder made;
    const fs::path& folder = made.path;
    edi::export_project("Jana2020", start.project, folder.string());
    // The export writes neutron patterns and the import reads X-ray ones, so only the header of
    // the .m90 is changed.
    std::ifstream in(folder / "project.m90");
    std::string text((std::istreambuf_iterator<char>(in)), {});
    in.close();
    for (const auto& [from, to] :
         {std::pair{std::string("radtype 2"), std::string("radtype 1")}, {" lpfactor 3", ""}}) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    }
    std::ofstream(folder / "project.m90") << text;
    const edi::Project back = edi::import_project((folder / "project.m50").string());
    const auto& held = *back.structures.front();
    INFO(
        "the origin, the letter, the position and the occupancy of the exported structure come "
        "back");
    CHECK(held.space_group.coord_system_code.value() == "2");
    CHECK(held.atom_sites.front()->wyckoff_letter.value() == "a");
    CHECK(held.atom_sites.front()->fract_x.value.get() == 0.125);
    CHECK(std::abs(held.atom_sites.front()->occupancy.value.get() - 1.) < 2e-5);
}
