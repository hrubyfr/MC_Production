

#include <fstream>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include <CLI/CLI.hpp>

#include <TFile.h>
#include <TTree.h>
#include <TBranch.h>
#include <TCanvas.h>
#include <TH1D.h>
#include <TH2D.h>
#include <TROOT.h>

#include <WCSimRootEvent.hh>
#include <WCSimRootGeom.hh>
#include <WCSimRootOptions.hh>

int main(int argc, char** argv) {
	CLI::App app{"Verify a WCSim output file"};
	std::string input_file;
	std::string output_root = "figures";

	app.add_option("input", input_file, "Input file")->required()->check(CLI::ExistingFile);
	app.add_option("-o,--output", output_root, "Base output folder for figures")
		->default_val(output_root);
	CLI11_PARSE(app, argc, argv);

	const std::filesystem::path output_dir =
		std::filesystem::path(output_root) / std::filesystem::path(input_file).stem();
	std::error_code error;
	std::filesystem::create_directories(output_dir, error);
	if (error) {
		std::cerr << "Could not create output folder " << output_dir << ": "
				  << error.message() << '\n';
		return 1;
	}

	TFile input_root(input_file.c_str(), "READ");
	if (input_root.IsZombie()) {
		std::cerr << "Could not open input file " << input_file << '\n';
		return 1;
	}

	TTree* geo_tree = dynamic_cast<TTree*>(input_root.Get("wcsimGeoT"));
	if (!geo_tree) {
		std::cerr << "Could not find TTree 'wcsimGeoT' in input file " << input_file << '\n';
		return 1;
	}
	WCSimRootGeom* geo = nullptr;
	geo_tree->SetBranchAddress("wcsimrootgeom", &geo);
	if (geo_tree->GetEntries() != 1) {
		std::cerr << "Expected exactly one entry in 'wcsimGeoT' in input file " << input_file << '\n';
		return 1;
	}
	geo_tree->GetEntry(0);
	

	TTree* tree = dynamic_cast<TTree*>(input_root.Get("wcsimT"));
	if (!tree) {
		std::cerr << "Could not find TTree 'wcsimT' in input file " << input_file << '\n';
		return 1;
	}

	WCSimRootEvent* event = nullptr;
	tree->SetBranchAddress("wcsimrootevent", &event);

	const int n_pmts = geo->GetWCNumPMT();
	TH1D h_charge("h_charge", "Digitized hit charge;Charge;Hits", 200, 0, 50);
	TH1D h_time("h_time", "Digitized hit time;Time [ns];Hits", 200, 0, 2000);
	TH1D h_tubes("h_tubes", "Tubes hit;Tube ID;Hits", n_pmts, 0, n_pmts + 1);
	TH2D h_charge_tube("h_charge_tube", "Charge on tube hit;Tube ID;Charge",
					   n_pmts, 0, n_pmts + 1, 200, 0, 50);
	TH2D h_time_tube("h_time_tube", "Time on tube hit;Tube ID;Time [ns]",
					 n_pmts, 0, n_pmts + 1, 200, 0, 2000);
	TH1D h_total_charge("h_total_charge", "Total charge per event;Total charge;Events", 200, 0, 20000);


	for (Long64_t i = 0; i < tree->GetEntries(); ++i) {
		tree->GetEntry(i);
		// Process the event here
		const auto trigger = dynamic_cast<WCSimRootTrigger*>(event->GetTrigger(0));
		if (!trigger) {
			std::cerr << "Could not get trigger for event " << i << '\n';
			continue;
		}

		double total_charge = 0;
		const auto digiHits = trigger->GetCherenkovDigiHits();
		for (int j = 0; j < trigger->GetNcherenkovdigihits(); ++j) {
			const auto digiHit = dynamic_cast<WCSimRootCherenkovDigiHit*>(digiHits->At(j));
			const auto digiHitTime = digiHit->GetT();
			const auto digiHitCharge = digiHit->GetQ();
			const auto digiHitPMT = digiHit->GetTubeId();
			h_charge.Fill(digiHitCharge);
			h_time.Fill(digiHitTime);
			h_tubes.Fill(digiHitPMT);
			h_charge_tube.Fill(digiHitPMT, digiHitCharge);
			h_time_tube.Fill(digiHitPMT, digiHitTime);
			total_charge += digiHitCharge;
		}
		h_total_charge.Fill(total_charge);
	}

	gROOT->SetBatch(kTRUE);
	TCanvas canvas("canvas", "Histogram", 1200, 800);
	const auto save_histogram = [&](TH1& histogram, const char* draw_option = "HIST") {
		canvas.Clear();
		histogram.Draw(draw_option);
		const auto png_path = output_dir / (std::string(histogram.GetName()) + ".png");
		canvas.SaveAs(png_path.c_str());
	};
	save_histogram(h_charge);
	save_histogram(h_time);
	save_histogram(h_tubes);
	save_histogram(h_charge_tube, "COLZ");
	save_histogram(h_time_tube, "COLZ");
	save_histogram(h_total_charge);

}
