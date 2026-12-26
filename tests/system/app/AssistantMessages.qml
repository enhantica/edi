// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app

TestCase {
    name: "AssistantMessages"
    when: windowShown

    function cleanupTestCase() {
        Session.assistant.clearHistory();
        Session.closeProject();
    }

    // Each message is sent once the reply to the one before it has ended.
    function test_two_messages() {
        const assistant = Session.assistant;
        verify(Session.startUntitledProject(), Session.lastError);
        assistant.showActions = false;
        assistant.signIn();
        for (const text of ["First message.", "Second message."]) {
            tryVerify(() => assistant.connected && assistant.draftAdmissionReady && assistant.state === "idle", 20000,
                      "The assistant is ready for a message");
            verify(assistant.submitDraft(text) !== "", assistant.lastError);
        }
        tryCompare(assistant, "state", "idle", 20000);
    }
}
