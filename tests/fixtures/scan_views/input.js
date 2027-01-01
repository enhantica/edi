.pragma library
// A failed private copy must never turn a fixture write into a relative cwd write.
function requirePrivateRoot(root) {
    if (!/^file:\/\/\/.+/.test(String(root)))
        throw Error("The scan fixture requires a nonempty absolute private project URL");
}
// Analytic input: the existing three-file scan container, hand-set temperatures
// and complete intensity bands. No application calculation supplies expectations.
function prepare(proof, root, kind) {
    requirePrivateRoot(root);
    const files = ["all594687.dat", "all594791.dat", "all594842.dat"];
    const levels = [0, 32, 64, 96, 128, 192, 255];
    if (kind === "excluded") {
        const file = "experiments/d20.edi";
        const text = proof.text(root, file).replace("1 0. 8", "1 35 45");
        if (!proof.write(root, file, text)) throw Error("The overlapping excluded-region witness could not be written");
    }
    const boundedStack = kind === "hover-placement" ? [32, 192, 149] :
        kind === "bounded-rows" ? [0, 128, 255] : null;
    // One point above zero has its own uncertainty: one value in every row says that nobody measured them (ADR-0126), and
    // the points of zero intensity would be left out.
    for (let row = 0; row < files.length; ++row) {
        let text = "XYDATA analytic scan\nTEMP " + (kind === "height" ? [100, 250, 400] : kind === "uneven-near" ? [100, 110, 1000] : kind === "uneven-far" ? [100, 990, 1000] : [100, 250, 700])[row] + "\n";
        // A dark row has one count, at every point or at its last: a file whose every point lies at or below zero holds
        // nothing to fit, and the scan refuses it.
        for (let i = 0; i <= 4096; ++i) {
            // The far row of uneven-near holds the lowest and the highest value of all: out of view, it sets neither end.
            const value = kind === "uneven-near" && row === 2 ? (i < 1400 ? 0 : 255) : boundedStack ? (i === 0 ? 0 : i === 4096 ? 255 : boundedStack[row]) : kind === "zoom" ? (row === 1 ? [0, 17, 230, 41, 180, 64, 255, 11][i % 8] : i === 4096 ? 1 : 0) : (kind === "rows" || kind === "height" || kind === "edges" || kind.startsWith("uneven-")) ? [1, 128, 255][row] : levels[Math.min(6, Math.floor(i * 7 / 4097))];
            text += (kind === "edges" ? [10,30,20][row] + i / 4096 * [40,60,60][row] : 10 + i / 40).toFixed(3) + " " + value + (i === 2049 ? " 2\n" : " 1\n");
        }
        if (!proof.write(root, "experiments/d20_scan/" + files[row], kind === "broken" && row === 1 ? "invalid pattern\n" : text))
            throw Error("The private analytic scan input could not be written");
    }
}
function splitBeerBanks(proof, root) {
    // The analytic chart fixtures exercise independent patterns made from the two measured banks.
    requirePrivateRoot(root);
    const file = "experiments/beer.edi";
    const blocks = proof.text(root, file).replace(/\r\n/g, "\n").split(/\ndata_/);
    if (blocks.length !== 2)
        throw Error("The analytic BEER input requires exactly two packed banks");
    for (const [index, name] of ["expt_n2", "expt_s2"].entries()) {
        const block = index === 0 ? blocks[index] : "data_" + blocks[index];
        const declaration = /^_edi\.dataset_id beer\r?\n/gm;
        if (!block.startsWith("data_" + name + "\n") || (block.match(declaration) || []).length !== 1)
            throw Error("The packed BEER bank must retain its authored ID and one dataset declaration: " + name);
        if (!proof.write(root, "experiments/" + name + ".edi", block.replace(declaration, "")))
            throw Error("The analytic fixture could not write an independent pattern: " + name);
    }
    if (!proof.remove(root, file))
        throw Error("The analytic fixture replaces the packed source with independent patterns");
}

function joint(proof, root, independent, axes = "tof") {
    splitBeerBanks(proof, root);
    for (const [row, name] of [[0,"expt_n2"],[1,"expt_s2"]]) {
        const file="experiments/"+name+".edi";
        let text=proof.text(root,file);
        const offset=[13,-19][row], slope=(axes === "tof-wide" ? [100000,250000] : [1000,2500])[row];
        for(const [key,value] of [["offset",offset],["linear",slope],["quadratic",0],["reciprocal",0]])
            text=text.replace(new RegExp("(_instrument.calib_d_to_tof_"+key+" )[^\\n]+"),function(match, prefix) { return prefix+value; });
        const header=text.indexOf("loop_\n_data.time_of_flight");
        if(header<0) throw Error("The independent joint fixture requires the declared measured-data loop");
        const cwl = axes === "cwl" || axes === "mixed" && row === 1;
        const wavelength=[1.54,1.87][row];
        text=text.slice(0,header);
        if(cwl) {
            text=text.replace("_experiment_type.beam_mode time-of-flight", '_experiment_type.beam_mode "constant wavelength"').replace("_peak_profile.function tof_pseudo_voigt", "_peak_profile.function cwl_tch_pseudo_voigt");
            text=text.replace(/^_instrument.calib_d_to_tof_.*\n/gm,"").replace(/^_instrument.setup_twotheta_bank.*\n/gm,"").replace(/^_instrument_profile\.broad_.*\n/gm, "");
            text+="_instrument.setup_wavelength "+wavelength+"\n_instrument.calib_twotheta_offset 0\n_instrument_profile.broad_gauss_u 0\n_instrument_profile.broad_gauss_v 0\n_instrument_profile.broad_gauss_w .15\n_instrument_profile.broad_lorentz_x 0\n_instrument_profile.broad_lorentz_y 0\n";
        }
        text+="loop_\n_data."+(cwl?"two_theta":"time_of_flight")+"\n_data.intensity_meas\n_data.intensity_meas_su\n";
        for(let index=0;index<=128;++index) {
            const sample=cwl?128-index:index;
            const d=(cwl?1.2:.8)+sample/64, intensity=Math.max(0,255*(1-Math.abs(sample-64)/16));
            const x=cwl?Math.asin(wavelength/(2*d))*360/Math.PI:offset+slope*d;
            text+=x.toFixed(8)+" "+intensity+" 1\n";
        }
        if(!proof.write(root,file,text)) throw Error("The analytic joint bank could not be written");
    }
    if(independent) {
        const file="analysis/analysis.edi", text=proof.text(root,file).replace(/_fitting_mode.type joint/,"_fitting_mode.type single");
        if(!proof.write(root,file,text)) throw Error("The independent fitting-mode control could not be written");
    }
}

function dense(proof, root, jointRows, count = 48, lowRows = []) {
    requirePrivateRoot(root);
    const pattern="XYDATA dense independent rows\n";
    if(!jointRows) {
        for(const name of ["all594687.dat","all594791.dat","all594842.dat"])
            if(!proof.remove(root,"experiments/d20_scan/"+name)) throw Error("The dense fixture replaces the original private scan files");
        for(let i=0;i<count;++i) {
            const signal=lowRows.length ? "10 0 1\n40 "+(lowRows.indexOf(i)>=0 ? 1 : 1000)+" 1\n80 0 1\n" : "10 10 1\n40 20 1\n80 10 1\n";
            const text=pattern+"TEMP "+(100+i*7+.345).toFixed(3)+"\n"+signal;
            if(!proof.write(root,"experiments/d20_scan/row_"+String(i).padStart(3,"0")+".dat",text)) throw Error("The dense independent scan file could not be written");
        }
    } else {
        splitBeerBanks(proof, root);
        const template=proof.text(root,"experiments/expt_n2.edi");
        for(let i=0;i<count;++i) {
            const name="row_"+String(i).padStart(3,"0");
            if(!proof.write(root,"experiments/"+name+".edi",template.replace(/^data_[^\n]+/,"data_"+name))) throw Error("The dense independent datablock could not be written");
        }
        for(const name of ["expt_n2","expt_s2"])
            if(!proof.remove(root,"experiments/"+name+".edi")) throw Error("The dense joint fixture replaces its original private banks");
    }
    return count;
}

// Unequal native supports: no band's missing column may borrow a neighbour.
function edgeBanks(proof, root) {
    requirePrivateRoot(root);
    joint(proof, root, false);
    for (const [row, name] of [[0,"expt_n2"],[1,"expt_s2"]]) {
        const file="experiments/"+name+".edi", old=proof.text(root,file);
        let text=old.slice(0,old.indexOf("loop_\n_data.time_of_flight")).replace(/loop_\n_excluded_region\.id[\s\S]*?\n\n/, "");
        text+="loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
        for(let i=0;i<=256;++i)
            text+=([10000,30000][row]+i/256*[40000,60000][row])+" "+[0,255][row]+" 1\n";
        if(!proof.write(root,file,text)) throw Error("The independent unequal-support bank could not be written");
    }
}

// Gaps with no measured endpoint inside, or many samples per screen column.
function gap(proof, root, dense, narrow = false) {
    requirePrivateRoot(root);
    const names = ["all594687.dat", "all594791.dat", "all594842.dat"];
    const file = "experiments/d20.edi";
    const limits = narrow ? [14.1249, 14.1251] : [14, 16];
    const previous = proof.text(root, file);
    let template = previous.slice(0, previous.indexOf("loop_\n_data.two_theta"));
    template = template.replace("1 0. 8", "1 " + limits.join(" "));
    template += "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n";
    // These exact conversion knots include the narrow interval and its centre.
    for (const x of [10, 12, 14, 14.1249, 14.125, 14.1251, 16, 18, 20])
        template += x + " 128 1\n";
    if (!proof.write(root, file, template))
        throw Error("The analytic excluded interval could not be written");
    const intensities = [64, 128, 255];
    const count = dense ? 10000 : 1;
    const angles = Array.from({length: count + 1}, (_, i) => Number((10 + 10 * i / count).toFixed(4)));
    for (let row = 0; row < names.length; ++row) {
        let text = "XYDATA independent gap\nTEMP " + [100, 250, 700][row] + "\n";
        for (const angle of angles)
            text += angle.toFixed(4) + " " + intensities[row] + " 1\n";
        if (!proof.write(root, "experiments/d20_scan/" + names[row], text))
            throw Error("The independent sparse or dense gap dataset could not be written");
    }
    return {angles, limits, intensities};
}

function coincident(proof, root, allEqual) {
    requirePrivateRoot(root);
    const original = ["all594687.dat", "all594791.dat", "all594842.dat"];
    for (const name of original)
        if (!proof.remove(root, "experiments/d20_scan/" + name))
            throw Error("The coincident fixture replaces every original scan file");
    const temperatures = allEqual ? [250, 250, 250] : [250, 100, 250, 700, 250];
    const intensities = allEqual ? [0, 128, 255] : [0, 64, 128, 192, 255];
    for (let row = 0; row < temperatures.length; ++row) {
        let text = "XYDATA independent coincident datasets\nTEMP " + temperatures[row] + "\n";
        for (let i = 0; i <= 256; ++i)
            text += (10 + i * .4).toFixed(3) + " " + (i === 256 ? Math.max(1, intensities[row]) : intensities[row]) + (i === 128 ? " 2\n" : " 1\n");
        if (!proof.write(root, "experiments/d20_scan/row_" + row + ".dat", text))
            throw Error("Every coincident dataset retains its own constant intensity");
    }
    return {temperatures, intensities};
}

// Both banks use linear time = offset + slope * d with different calibrations.
// The single-bank scan pads its calibration boundary and leaves a distinct
// interior dead row. The series gives the banks different counts at the same d.
function measuredTofMembership(proof, root, series) {
    requirePrivateRoot(root);
    joint(proof, root, false);
    const banks = series ? ["expt_n2", "expt_s2"] : ["expt_n2"];
    if (!series && !proof.remove(root, "experiments/expt_s2.edi"))
        throw Error("The padded scan uses one private TOF experiment");
    for (const [index, bank] of banks.entries()) {
        const offset = [13, -19][index], slope = [1000, 2500][index];
        const rows = series
            ? [[1, 21, 2], [2, index === 0 ? 900 : 300, 2], [3, 37, 2], [4, 22, 2]]
            : [[0, 0, 0], [1, 123, 2], [2, 40, 2], [3, 900, 0], [4, 28, 2], [5, 18, 2]];
        const text = rows.map(([d, y, su]) => [offset + slope * d, y, su].join(" ")).join("\n") + "\n";
        const file = "experiments/" + bank + ".edi", original = proof.text(root, file);
        const header = original.indexOf("loop_\n_data.time_of_flight");
        if (header < 0)
            throw Error("The TOF membership fixture requires its experiment's measured-data loop");
        let setup = original.slice(0, header)
            .replace(/loop_\n_excluded_region\.id[\s\S]*?\n\n/, "")
            .replace(/^(ferrite|austenite) [^\n]+$/gm, "$1 1");
        if (series && index === 0) {
            const excluded = offset + slope * 2;
            setup += "loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n"
                + "1 " + excluded + " " + excluded + "\n\n";
        }
        if (!proof.write(root, file, setup + "loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n" + text))
            throw Error("The independently authored TOF template could not be written");
        for (const frame of ["first", "later"])
            if (!proof.write(root, "scan/" + frame + "_" + bank + ".xye", text))
                throw Error("Both independent TOF scan files must be written in full");
    }
    let analysis = "_edi.schema_version 3\n_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n";
    if (series)
        analysis += "loop_\n_sequential_fit_experiment.experiment_id\n_sequential_fit_experiment.file_pattern\n"
            + banks.map(bank => bank + ' "*_' + bank + '.xye"').join("\n") + "\n";
    else
        analysis += '_sequential_fit.file_pattern "*.xye"\n_sequential_fit.template_file first_expt_n2.xye\n';
    if (!proof.write(root, "analysis/analysis.edi", analysis))
        throw Error("The scan fixture requires its own series declaration");
}

// Construct independent series files and their matching TOF templates from d-space rows.
function reductionSeries(proof, root, banks, regions, series = true, settings = null) {
    requirePrivateRoot(root);
    joint(proof, root, false);
    const names = ["expt_n2", "expt_s2"];
    for (const [index, name] of names.entries()) {
        const file = "experiments/" + name + ".edi";
        if (!banks[index]) {
            if (!proof.remove(root, file))
                throw Error("The projected witness needs just the authored bank");
            continue;
        }
        const original = proof.text(root, file);
        let setup = original.split("loop_\n_data.time_of_flight")[0]
            .replace(/loop_\n_excluded_region\.id[\s\S]*?\n\n/, "")
            .replace(/^(ferrite|austenite) [^\n]+$/gm,
                     (line, phase) => phase + " " + (settings ? settings[phase] : 1));
        if (settings) {
            setup = setup.replace(/^_instrument.setup_twotheta_bank .*$/m,
                                  "_instrument.setup_twotheta_bank " + [60, 90][index])
                         .replace(/loop_\n_background.id[\s\S]*?\n\n/,
                                  "loop_\n_background.id\n_background.position\n_background.intensity\n"
                                  + "1 1000 60\n2 1004 120\n\n");
        }
        const time = d => [13, -19][index] + [1000, 2500][index] * d;
        const text = banks[index].map(([d, count, sigma = 1]) =>
            [time(d).toFixed(8), count, sigma].join(" ")).join("\n") + "\n";
        if (regions[index]?.length)
            setup += "loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n"
                + regions[index].map(([a, b], i) => [i + 1, time(a).toFixed(8), time(b).toFixed(8)].join(" ")).join("\n") + "\n\n";
        if (!proof.write(root, file, setup + "loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n" + text))
            throw Error("The chart witness writes every authored template row");
        if (!settings)
            for (const frame of ["first", "later"])
                if (!proof.write(root, "scan/" + frame + "_" + name + ".xye", text))
                    throw Error("The chart witness writes every authored scan row");
    }
    let analysis = "_edi.schema_version 3\n_fitting_mode.type " + (settings ? "joint" : "sequential") + "\n";
    if (!settings) {
        analysis += "_sequential_fit.data_dir scan\n";
        analysis += series
            ? "loop_\n_sequential_fit_experiment.experiment_id\n_sequential_fit_experiment.file_pattern\n"
                 + names.map(bank => bank + ' "*_' + bank + '.xye"').join("\n") + "\n"
            : '_sequential_fit.file_pattern "*.xye"\n_sequential_fit.template_file first_expt_n2.xye\n';
    }
    if (!proof.write(root, "analysis/analysis.edi", analysis))
        throw Error("The witness writes its independent fit and series declaration");
}
