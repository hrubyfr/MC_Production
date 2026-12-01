#include <iostream>

#include <TTree.h>
#include <TFile.h>

constexpr float WCTE_PRISM_HEIGHT = 2714.235;
constexpr float WCTE_PRISM_APOTHEM = 2714.235;
constexpr int WCTE_PRISM_SIDES = 16;


int findEntryExitPoint() {
    TString filename = "/home/frantisek/cernbox/MC_Production/out/"
                       "wcsim_mu-_RealisticBeam_680MeV_0cm_Esigma10MeV_"
                       "Bsigma2cm__PrimaryTruth_merged.root";
    const auto file = TFile::Open(filename, "READ");
    if (!file || file->IsZombie()) {
        std::cerr << "Cannot open " << filename << std::endl;
        return 1;
    }

    TTree *tree = nullptr;
    file->GetObject("AllSecondaries", tree);
    if (!tree) {
        std::cerr << "AllSecondaries not found" << std::endl;
        return 1;
    }

    const auto n_entries = tree->GetEntries();
    tree->Print();

    Int_t evt, pdg, trk;
    tree->SetBranchAddress("evt", &evt);
    tree->SetBranchAddress("pdg", &pdg);
    tree->SetBranchAddress("trk", &trk);

    float x_cm, y_cm, z_cm;
    float post_x_cm, post_y_cm, post_z_cm;
    tree->SetBranchAddress("x_cm", &x_cm);
    tree->SetBranchAddress("y_cm", &y_cm);
    tree->SetBranchAddress("z_cm", &z_cm);
    tree->SetBranchAddress("post_x_cm", &post_x_cm);
    tree->SetBranchAddress("post_y_cm", &post_y_cm);
    tree->SetBranchAddress("post_z_cm", &post_z_cm);

    for (Long64_t i = 0; i < n_entries; ++i) {
        if (tree->GetEntry(i) <= 0) continue;
        tree->GetEntry(i);
        std::cout << "Entry " << i << ": evt=" << evt << ", pdg=" << pdg << ", trk=" << trk
                  << ", x_cm=" << x_cm << ", y_cm=" << y_cm << ", z_cm=" << z_cm
                  << ", post_x_cm=" << post_x_cm << ", post_y_cm=" << post_y_cm << ", post_z_cm=" << post_z_cm
                  << std::endl;
        auto find_candidate_entry = [&](float x, float y, float z) {
            return (x != 0.0f || y != 0.0f || z != 0.0f);
        };
    }
}