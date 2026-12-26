// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import EasyApplication.Gui.Elements as Elements

// The Account dialog's table (edi ADR-0108 §9): each account's tags, the usage the connected runtime reports
// included, where it comes from, and on every row an enabled Sign out, or Remove from edi for a shared login.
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
            "existingLogin": false,
            "listed": true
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
            "existingLogin": true,
            "listed": true
        })

    Elements.RadioButton {
        id: sample
        checked: true
    }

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
    function test_d_every_row_signs_out_or_removes() {
        const list = made([test.claude, test.chatgpt]);
        tryVerify(() => found(list, "assistant.signOut").length === 2);
        const buttons = found(list, "assistant.signOut");
        verify(buttons[0].enabled && buttons[1].enabled, "every row's button is enabled");
        compare(buttons[0].text, "Sign out");
        compare(buttons[1].text, "Remove from edi");
    }
    function test_e_the_origin_words_match_the_connect_dialog() {
        const list = made([test.claude, test.chatgpt]);
        verify(list.detail(test.claude).startsWith("added in edi"));
        verify(list.detail(test.chatgpt).startsWith("your existing login"));
    }
    function test_g_a_row_selects_and_never_connects() {
        // The dialog's Connect connects the selected account; the table itself has no connect action.
        const list = made([test.claude, test.chatgpt]);
        verify(list.connectRequested === undefined, "the table has no connect signal");
        tryVerify(() => found(list, "assistant.switchAccount").length === 2);
        const radios = found(list, "assistant.switchAccount");
        verify(radios[0].checked && !radios[1].checked, "The active account is the selected row");
        // The account row previously painted its own accent ring and dot.
        // It now has the same indicator geometry as the ordinary radio.
        const radio = radios[0];
        verify(radio.indicator !== undefined && radio.indicator !== null,
               "The active account has the shared radio indicator");
        function geometry(control) {
            const ring = control.indicator;
            const dot = Array.from(ring.children).find(item =>
                item.radius > 0 && item.width > 0 && item.width < ring.width);
            verify(dot !== undefined, "Each selected radio has a visible inner dot");
            return [ring.width, ring.height, ring.border.width, dot.x, dot.y, dot.width, dot.height];
        }
        compare(geometry(radio), geometry(sample), "The active account uses the base ring and dot geometry");
    }
    function test_f_an_unlisted_account_stays_out_of_the_table() {
        const hidden = Object.assign({}, test.chatgpt, {
            "listed": false
        });
        const list = made([test.claude, hidden]);
        tryVerify(() => found(list, "assistant.signOut").length === 1);
    }
}
