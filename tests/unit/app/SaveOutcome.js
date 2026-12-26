// SPDX-License-Identifier: BSD-3-Clause

// Observe the actual Session completion when Save is waiting for an edit.
function verifySave(test, session, start, message) {
    const outcomes = [];
    const record = saved => outcomes.push(saved);
    session.deferredSaveSettled.connect(record);
    try {
        const saved = start();
        if (!saved && session.saveGoesOn()) {
            test.tryVerify(() => outcomes.length > 0, 5000, message);
            test.compare(outcomes, [true], message + ": " + session.lastError);
        } else {
            test.verify(saved, message + ": " + session.lastError);
        }
    } finally {
        session.deferredSaveSettled.disconnect(record);
    }
}
