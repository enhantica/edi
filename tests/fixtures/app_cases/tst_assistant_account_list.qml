// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The Account dialog's table (edi ADR-0108 §9): each account's tags, the usage the connected runtime reports
// included, and a Sign out on every row, the active one's too while it is not connected.
TestCase {
    id: test

    name: "AssistantAccountList"
    when: windowShown
    width: 700
    height: 400
    visible: true

    readonly property var claude: ({
            "provider": "claude",
            "providerName": "Claude",
            "id": "claude-one",
            "email": "you@example.invalid",
            "plan": "claude_ultra",
            "host": "",
            "active": true,
            "installed": true,
            "lastUsed": 0,
            "signOutWhileInactive": true
        })
    readonly property var chatgpt: ({
            "provider": "chatgpt",
            "providerName": "ChatGPT",
            "id": "",
            "email": "you@example.invalid",
            "plan": "pro",
            "host": "",
            "active": false,
            "installed": true,
            "lastUsed": 0,
            "signOutWhileInactive": false
        })

    Component {
        id: listComponent

        AssistantAccountList {
            width: 640
        }
    }

    function made(accounts, usage) {
        const list = createTemporaryObject(listComponent, test, {
            "accounts": accounts,
            "activeUsage": usage ?? ""
        });
        verify(list !== null);
        waitForRendering(list);
        return list;
    }
    // Every item below `item` with the given object name, or every tag chip (an item with `label` and `ink`).
    function found(item, name) {
        let result = [];
        for (const child of item.children) {
            if (name === "" ? child.label !== undefined && child.ink !== undefined : child.objectName === name)
                result.push(child);
            result = result.concat(found(child, name));
        }
        return result;
    }
    function test_a_known_usage_shows_as_a_tag() {
        const list = made([test.claude], "11% used");
        tryVerify(() => found(list, "").length === 3);
        compare(found(list, "").map(chip => chip.label), ["Claude", "Ultra", "11% used"]);
    }
    function test_b_no_usage_no_tag() {
        const list = made([test.claude]);
        tryVerify(() => found(list, "").length === 2);
        compare(found(list, "").map(chip => chip.label), ["Claude", "Ultra"]);
    }
    function test_c_the_plan_tag_takes_the_neutral_tone() {
        const list = made([test.claude]);
        tryVerify(() => found(list, "").length === 2);
        const plan = found(list, "")[1];
        verify(Qt.colorEqual(plan.ink, list.neutralInk[0]) || Qt.colorEqual(plan.ink, list.neutralInk[1]));
    }
    function test_d_the_active_account_signs_out_while_not_connected() {
        const list = made([test.claude, test.chatgpt]);
        tryVerify(() => found(list, "assistant.signOut").length === 2);
        const buttons = found(list, "assistant.signOut");
        verify(buttons[0].enabled, "the active row's Sign out");
        verify(!buttons[1].enabled, "the inactive default ChatGPT login signs out only while active");
    }
}
