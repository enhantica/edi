// SPDX-License-Identifier: BSD-3-Clause
import QtTest
import EdiScanFitScaling 1.0

TestCase {
    name: "ScanFitScaling"

    function test_fitted_result_work_stays_flat() {
        const small = ScanFitScaling.measure(200);
        const large = ScanFitScaling.measure(2000);
        const receipt = JSON.stringify({small, large});
        console.log(receipt);
        verify(!small.error && !large.error, "Both real view models must take the synthetic results: " + receipt);
        for (const observed of [small, large]) {
            compare(observed.progress, observed.expected, "Fit progress counts every delivered result");
            compare(observed.group, observed.expected, "The experiment chip counts every delivered result");
            compare(observed.fittedRows, observed.expected, "The dataset table exposes every delivered result");
            compare(observed.nextFitted, false, "The parked next file stays unfitted in the dataset table");
            verify(observed.pacedRows > 0 && observed.burstRows >= observed.burst && observed.queued > 0, "Real row and event traffic must reach the owner: " + receipt);
        }
        verify(large.pacedRows <= 2 * small.pacedRows, "Dataset rows re-announced per paced result stay flat as the scan grows: " + receipt);
        verify(large.burstRows <= 2 * small.burstRows, "Dataset rows re-announced per burst result stay flat as the scan grows: " + receipt);
        verify(Math.max(small.queued, large.queued) <= 6, "A burst queued before one owner turn uses a bounded number of deliveries: " + receipt);
    }
}
