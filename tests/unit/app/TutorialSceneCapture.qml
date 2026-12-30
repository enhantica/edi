// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

QtObject {
    property Component captureItem: Component {
        Item {}
    }

    function grab(test, scene) {
        const image = test.grabImage(scene);
        const ratio = scene.Screen.devicePixelRatio;
        const width = Math.round(scene.width * ratio), height = Math.round(scene.height * ratio);
        if (image.width >= width && image.height >= height)
            return image;

        // Offscreen software grabs can have physical pixels cropped to
        // logical dimensions. Request the rest of the same window.
        const capture = captureItem.createObject(scene, {
            width: width / (image.width / scene.width),
            height: height / (image.height / scene.height)
        });
        try {
            return test.grabImage(capture);
        } finally {
            capture.destroy();
        }
    }
}
