import java.nio.file.Files;
import java.nio.file.Path;
import it.unitn.ing.rista.diffr.AtomSite;
import it.unitn.ing.rista.diffr.DataFileSet;
import it.unitn.ing.rista.diffr.DiffrDataFile;
import it.unitn.ing.rista.diffr.FilePar;
import it.unitn.ing.rista.diffr.Parameter;
import it.unitn.ing.rista.diffr.Phase;
import it.unitn.ing.rista.diffr.RadiationType;
import it.unitn.ing.rista.diffr.Sample;
import it.unitn.ing.rista.util.Constants;
import it.unitn.ing.rista.util.MaudPreferences;

class MaudListing {
    public static void main(String[] args) throws Exception {
        Constants.textonly = true;
        MaudPreferences.loadPreferences();
        java.util.Locale.setDefault(java.util.Locale.ROOT);
        Constants.initConstants();
        Path source = Path.of(args[0]).toAbsolutePath();
        FilePar model = new FilePar(source.getFileName().toString());
        model.setDirectory(source.getParent() + "/");
        try (var reader = Files.newBufferedReader(source)) {
            model.readall(reader, null);
        }
        for (int i = 0; i < model.samplesNumber(); i++) {
            Sample sample = model.getSample(i);
            System.out.printf("MODEL|sample|%s|%d|%d%n", sample.getLabel(), sample.phasesNumber(), sample.datasetsNumber());
            for (int j = 0; j < sample.datasetsNumber(); j++) {
                DataFileSet dataSet = sample.getDataSet(j);
                RadiationType lines = dataSet.getInstrument().getRadiationType();
                for (int k = 0; k < lines.getLinesCount(); k++) {
                    System.out.printf("MODEL|line|%.8f|%.8f%n",
                        lines.getRadiationWavelength(k), lines.getRadiationWeigth(k));
                }
                for (int k = 0; k < dataSet.datafilesnumber(); k++) {
                    DiffrDataFile data = dataSet.getDataFile(k);
                    double[] observations = data.getXDataOriginal();
                    if (observations == null) continue;
                    for (int n = 0; n < observations.length; n++) {
                        System.out.printf("MODEL|point|%.8f|%.8f|%.8f%n",
                            observations[n], data.getYData(n), data.getWeight(n, 1));
                    }
                }
            }
            for (int j = 0; j < sample.phasesNumber(); j++) {
                Phase phase = sample.getPhase(j);
                System.out.printf("MODEL|phase|%s|%s|%.8f|%.8f|%.8f|%.8f|%.8f|%.8f%n",
                    phase.getLabel(), phase.getSpaceGroupHM(),
                    phase.getCellValue(0), phase.getCellValue(1), phase.getCellValue(2),
                    phase.getCellValue(3), phase.getCellValue(4), phase.getCellValue(5));
                for (AtomSite atom : phase.getFullAtomList()) {
                    Parameter x = atom.getLocalCoordX();
                    Parameter y = atom.getLocalCoordY();
                    Parameter z = atom.getLocalCoordZ();
                    Parameter b = atom.getBfactor();
                    System.out.printf("MODEL|atom|%s|%s|%.8f|%.8f|%.8f|%.8f|%.8f|%s|%s|%s|%s|%s%n",
                        phase.getLabel(), atom.getLabel(), x.getValueD(), y.getValueD(),
                        z.getValueD(), atom.getOccupancy().getValueD(), b.getValueD(),
                        x.getFree(), y.getFree(), z.getFree(), b.getFree(), b.getRefparameter() != null);
                    if (b.getRefparameter() != null) {
                        System.out.printf("MODEL|Biso-tie|%s|%s|%s|%s%n",
                            phase.getLabel(), atom.getLabel(), b.getConstant(), b.getRatio());
                    }
                }
            }
        }
        System.exit(0);
    }
}
