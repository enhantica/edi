import QtQuick
import QtTest
import ReportBoundaryAcceptance 1.0

Item {
    TestCase {
        name: "ScanTemporaryAliases"
        readonly property int allResults: 127

        function test_clear_optional_scan_outputs_data() {
            const masks = [0, allResults];
            for (let index = 0; index < 7; ++index)
                masks.push(1 << index, allResults ^ (1 << index));
            return masks.map(mask => ({tag: String(mask), mask}));
        }
        function test_clear_optional_scan_outputs(data) {
            const facts = BoundaryProof.scanTemporary("clearFiles", "none", false, 0, false, data.mask);
            verify(facts.setupError === undefined, "Reset reaches the ordinary scan file owner");
            compare(facts.refusal, "", "Reset accepts any supported subset of scan outputs");
            compare(facts.cleared, data.mask !== 0, "Reset reports a change only when scan outputs were present");
            compare(facts.publishedAfter, {carried: facts.publishedBefore.carried},
                "Reset removes only scan outputs and preserves the exact carried bytes");
            compare(facts.after, facts.before, "Reset preserves every unrelated outside byte");
            verify(!facts.retainedResults, "Reset leaves no set-aside copy of the removed results");
        }
        function test_all_scan_file_helpers_detach_temporary_entries_data() {
            const cases = [];
            for (const route of ["writeRun", "putRunFile", "swapRunFile", "clearFiles", "restoreRunFile", "dropRunFile", "removeRunFile"])
                for (const alias of ["symbolic", "hard", "carried", "none"])
                    for (const linked of [false, true])
                        for (const late of (["restoreRunFile", "dropRunFile", "removeRunFile"].includes(route) ? [false] : [false, true]))
                            for (const which of (route === "clearFiles" ? [0, 1, 2, 3, 4, 5, 6] : [2]))
                                cases.push({
                                    tag: [route, alias, linked, late, which].join("-"),
                                    route,
                                    alias,
                                    linked,
                                    late,
                                    which
                                });
            return cases;
        }
        function test_all_scan_file_helpers_detach_temporary_entries(data) {
            const facts = BoundaryProof.scanTemporary(data.route, data.alias, data.linked, data.which, data.late, allResults);
            verify(facts.setupError === undefined, "The independent scan alias fixture reaches the actual helper: " + facts.setupError);
            compare(JSON.stringify(facts.after), JSON.stringify(facts.before), "Every scan writer preserves outside inode bytes, including aliases created while detaching a linked analysis folder");
            verify(facts.carried, "All scan clear, restore, swap, drop and write helpers preserve carried artifacts");
            if (data.late) {
                verify(facts.receipt, "The late scan refusal reaches a real rename during the file transaction");
                verify(facts.refusal.length > 0, "The scan helper reports the actual later publication failure");
                compare(JSON.stringify(facts.publishedAfter), JSON.stringify(facts.publishedBefore), "A failed scan publication preserves all previously published file bytes");
                if (data.route === "clearFiles")
                    verify(!facts.cleared, "A rolled-back Reset reports no cleared results");
            } else if (data.route === "clearFiles") {
                compare(facts.refusal, "", "Reset succeeds with each kind of result alias");
                verify(facts.cleared, "Reset reports the removal of the result generation");
                compare(facts.publishedAfter, {carried: facts.publishedBefore.carried}, "Reset removes all seven outputs and preserves the exact carried bytes");
                verify(!facts.retainedResults, "Reset publishes no set-aside copy of the removed results");
            } else if (data.alias === "none") {
                compare(facts.refusal, "", "The same scan helper succeeds with an unaliased temporary entry");
            }
        }
    }
}
