import it.unitn.ing.rista.diffr.FilePar;
import it.unitn.ing.rista.diffr.Phase;
import it.unitn.ing.rista.diffr.instbroad.InstrumentBroadeningPVCaglioti;
import it.unitn.ing.rista.diffr.sizestrain.SizeStrainSymIso;
import it.unitn.ing.rista.util.Constants;
import it.unitn.ing.rista.util.MaudPreferences;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Locale;

/** Calculate one powder pattern directly with MAUD FilePar, without a window or fitting cycle. */
class MaudProfile {
    public static void main(String[] args) throws Exception {
        if (args.length != 2 && args.length != 5 && args.length != 6) {
            throw new IllegalArgumentException("Expected PAR OUTPUT [CIF XYE CASE [SECOND_CIF]]");
        }
        Path input = Path.of(args[0]).toAbsolutePath();
        MaudPreferences.loadPreferences();
        Constants.textonly = true;
        Constants.stdoutput = Constants.NO_OUTPUT;
        Constants.initConstants();

        FilePar project = new FilePar(input.getFileName().toString());
        project.setDirectory(input.getParent().toString() + "/");
        try (var reader = Files.newBufferedReader(input)) {
            project.readall(reader, null);
        }

        if (args.length >= 5) {
            boolean broadened = args[4].equals("broadened");
            var sample = project.getActiveSample();
            sample.loadPhase(args[2], false);
            if (args.length == 6) {
                sample.loadPhase(args[5], false);
            }
            var phase = sample.getPhase(0);
            phase.getParameter(Phase.scaleFactorID).setValue(0.4 * Math.pow(5.6402, 6) / 4);
            var size = (SizeStrainSymIso) phase.getActiveSizeStrainSym();
            size.getCrystalliteSize().setValue(
                    broadened ? 2 * 1.54056 * 180 / (Math.pow(Math.PI, 1.5) * 0.1) : 0);
            size.getMicrostrain().setValue(
                    broadened ? 0.1 * Math.PI / (360 * Math.sqrt(8 * Math.log(2))) : 0);
            sample.getlayer(0).setPhaseQuantity(0, "1");
            if (args.length == 6) {
                var second = sample.getPhase(1);
                second.getParameter(Phase.scaleFactorID).setValue(0.22 * Math.pow(6.1, 6) / 4);
                var secondWidth = (SizeStrainSymIso) second.getActiveSizeStrainSym();
                secondWidth.getCrystalliteSize().setValue(0);
                secondWidth.getMicrostrain().setValue(0);
                sample.getlayer(0).setPhaseQuantity(1, "1");
            }
            var dataset = sample.getActiveDataSet(0);
            dataset.addDataFileforName(args[3], true);
            var instrument = dataset.getInstrument();
            instrument.setIntensity("1");
            var radiation = instrument.getRadiationType();
            radiation.removeAllRadiations();
            radiation.addRadiation("CuKa1");
            radiation.getRadiation(0).setRadiation("CuKa1", 1.54056, 1.0);
            if (args[4].equals("doublet")) {
                radiation.addRadiation("CuKa2");
                radiation.getRadiation(1).setRadiation("CuKa2", 1.54439, 0.5);
            }
            var broadening = (InstrumentBroadeningPVCaglioti) instrument.getInstrumentBroadening();
            broadening.getCaglioti(0).setValue(0.04);
            broadening.getCaglioti(1).setValue(-0.02);
            broadening.getCaglioti(2).setValue(0.1);
            for (int i = 0; i < broadening.getgaussiannumber(); i++) {
                broadening.getGaussian(i).setValue(0);
            }
            for (int i = 0; i < broadening.getasymmetrynumber(); i++) {
                broadening.getAsymmetry(i).setValue(0);
            }
        }
        project.prepareIteration(false);
        project.computeFirstFit();

        var sample = project.getActiveSample();
        var pattern = sample.getActiveDataSet(0).getActiveDataFile(0);
        int count = 0;
        double max = 0;
        try (var output = Files.newBufferedWriter(Path.of(args[1]))) {
            for (int i = pattern.startingindex; i < pattern.finalindex; i++) {
                double y = pattern.getFit(i);
                if (!Double.isFinite(y)) {
                    throw new IllegalStateException("FilePar produced a nonfinite powder intensity");
                }
                output.write(String.format(Locale.ROOT, "%.17g %.17g %.17g%n",
                        pattern.getXData(i), y, pattern.getBkgFit(i)));
                count++;
                max = Math.max(max, y);
            }
        }
        if (count < 2 || max <= 0) {
            throw new IllegalStateException("FilePar did not calculate a nonzero powder profile");
        }
        System.out.printf(Locale.ROOT, "HEADLESS %d %.10f%n", count, max);
        System.exit(0);
    }
}
