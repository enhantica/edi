---
template: gui.html
---

# Fit with the AI assistant

The app has an AI assistant built in. Give it a structure and a measured pattern and ask it to fit the structure: it asks for what the files do not say, then sets up the project and fits it in stages, as the tutorials do by hand. This page follows one run on La₀.₅Ba₀.₅CoO₃ measured on HRPT, the data of lesson [3.3. Your first fit](lessons/3.3.md).

## Get the two files

Download them from EasyDiffraction's collection:

- [tutorial-lbco.cif](https://raw.githubusercontent.com/enhantica/edi-data/main/structures/tutorial-lbco.cif): the structure.
- [tutorial-hrpt.xye](https://raw.githubusercontent.com/enhantica/edi-data/main/data/tutorial-hrpt.xye): the measured pattern.

## Open and connect

The assistant needs the desktop app and a ChatGPT account (see [AI assistant](../../user-guide/ai-assistant/index.md)). Open it with the robot button in the toolbar and connect.

<div class="gui-viewer" markdown="1">


=== "Panel"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-panel.webp?v=c007c60ee515" data-gui-dark="5746b87c3556" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Open the assistant from the toolbar"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Open the assistant from the toolbar"><title>Open the assistant from the toolbar</title><defs><clipPath id="gui-clip-assistant-panel-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-panel.webp?v=c007c60ee515" data-gui-dark="5746b87c3556" width="1480" height="800" clip-path="url(#gui-clip-assistant-panel-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-panel-overview-1" data-gui-area="sidebar" data-gui-parts="[[1378,80,94.59999999999991,35]]" d="M1379.000 85.000 Q1379.000 81.000 1383.000 81.000 L1467.600 81.000 Q1471.600 81.000 1471.600 85.000 L1471.600 110.000 Q1471.600 114.000 1467.600 114.000 L1383.000 114.000 Q1379.000 114.000 1379.000 110.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

=== "Connect"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-connect.webp?v=62e726752753" data-gui-dark="d578bb497739" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Connect the assistant"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Connect the assistant"><title>Connect the assistant</title><defs><clipPath id="gui-clip-assistant-connect-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-connect.webp?v=62e726752753" data-gui-dark="d578bb497739" width="1480" height="800" clip-path="url(#gui-clip-assistant-connect-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

</div>

## Show actions

With **Show actions** on, the app shows each action the assistant takes as it works, on the control it uses. This run leaves it off, so the assistant works in the background and reports in the chat.

<figure class="gui-figure" data-gui-figure>
<a class="gui-image-link" href="../../assets/gui/assistant/assistant-ready.webp?v=12194ac8fc9e" data-gui-dark="8e4cf9cb1dd9" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: The assistant is connected; Show actions is off"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="The assistant is connected; Show actions is off"><title>The assistant is connected; Show actions is off</title><defs><clipPath id="gui-clip-assistant-ready-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-ready.webp?v=12194ac8fc9e" data-gui-dark="8e4cf9cb1dd9" width="1480" height="800" clip-path="url(#gui-clip-assistant-ready-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-ready-overview-1" data-gui-area="sidebar" data-gui-parts="[[890.5,706.2,120,26.25]]" d="M891.500 711.200 Q891.500 707.200 895.500 707.200 L1005.500 707.200 Q1009.500 707.200 1009.500 711.200 L1009.500 727.450 Q1009.500 731.450 1005.500 731.450 L895.500 731.450 Q891.500 731.450 891.500 727.450 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

</figure>

## Ask for the fit

Attach both files with the **+** button, ask it to fit the crystal structure, and send. The app asks before it shares the project and the files.

<div class="gui-viewer" markdown="1">


=== "Message"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-ask.webp?v=234b1ab0c895" data-gui-dark="5811960f9812" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Attach the two files and ask for the fit"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Attach the two files and ask for the fit"><title>Attach the two files and ask for the fit</title><defs><clipPath id="gui-clip-assistant-ask-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-ask.webp?v=234b1ab0c895" data-gui-dark="5811960f9812" width="1480" height="800" clip-path="url(#gui-clip-assistant-ask-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-ask-overview-1" data-gui-area="sidebar" data-gui-parts="[[856.5,600.5,599,46.200000000000045]]" d="M857.500 605.500 Q857.500 601.500 861.500 601.500 L1450.500 601.500 Q1454.500 601.500 1454.500 605.500 L1454.500 641.700 Q1454.500 645.700 1450.500 645.700 L861.500 645.700 Q857.500 645.700 857.500 641.700 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

=== "Approve"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-approve.webp?v=80f96c4b17ff" data-gui-dark="f8d1f57e8e81" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Approve sharing the project information and the files"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Approve sharing the project information and the files"><title>Approve sharing the project information and the files</title><defs><clipPath id="gui-clip-assistant-approve-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-approve.webp?v=80f96c4b17ff" data-gui-dark="f8d1f57e8e81" width="1480" height="800" clip-path="url(#gui-clip-assistant-approve-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

</div>

## Answer its questions

The pattern does not say what sample, radiation or wavelength was used, so the assistant asks, one card at a time. Choose an option or write the answer on the card, and it fits the structure.

<div class="gui-viewer" markdown="1">


=== "Question"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-question.webp?v=ecd3e9bf9a29" data-gui-dark="5ff82c0aeb09" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: The assistant asks what the files do not say"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="The assistant asks what the files do not say"><title>The assistant asks what the files do not say</title><defs><clipPath id="gui-clip-assistant-question-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-question.webp?v=ecd3e9bf9a29" data-gui-dark="5ff82c0aeb09" width="1480" height="800" clip-path="url(#gui-clip-assistant-question-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-question-overview-1" data-gui-area="sidebar" data-gui-parts="[[846,133,620,458]]" d="M847.000 138.000 Q847.000 134.000 851.000 134.000 L1461.000 134.000 Q1465.000 134.000 1465.000 138.000 L1465.000 586.000 Q1465.000 590.000 1461.000 590.000 L851.000 590.000 Q847.000 590.000 847.000 586.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[595.46875,0,59.734375,77]]" d="M596.469 5.000 Q596.469 1.000 600.469 1.000 L650.203 1.000 Q654.203 1.000 654.203 5.000 L654.203 72.000 Q654.203 76.000 650.203 76.000 L600.469 76.000 Q596.469 76.000 596.469 72.000 Z" /></svg></a>

    </figure>

=== "Fitted"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-fitted.webp?v=4379c0e27319" data-gui-dark="a2aaad3df2e9" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: Answer, and the assistant fits the structure"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="Answer, and the assistant fits the structure"><title>Answer, and the assistant fits the structure</title><defs><clipPath id="gui-clip-assistant-fitted-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-fitted.webp?v=4379c0e27319" data-gui-dark="a2aaad3df2e9" width="1480" height="800" clip-path="url(#gui-clip-assistant-fitted-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-fitted-overview-1" data-gui-area="sidebar" data-gui-parts="[[846,133,620,481]]" d="M847.000 138.000 Q847.000 134.000 851.000 134.000 L1461.000 134.000 Q1465.000 134.000 1465.000 138.000 L1465.000 609.000 Q1465.000 613.000 1461.000 613.000 L851.000 613.000 Q847.000 613.000 847.000 609.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[727.453125,0,84.90625,77]]" d="M728.453 5.000 Q728.453 1.000 732.453 1.000 L807.359 1.000 Q811.359 1.000 811.359 5.000 L811.359 72.000 Q811.359 76.000 807.359 76.000 L732.453 76.000 Q728.453 76.000 728.453 72.000 Z" /></svg></a>

    </figure>

=== "Pattern"

    <figure class="gui-figure" data-gui-figure>
    <a class="gui-image-link" href="../../assets/gui/assistant/assistant-result.webp?v=abb55fa912c0" data-gui-dark="f86f036593b2" data-gui-open aria-haspopup="dialog" aria-label="Enlarge screenshot: The fitted pattern on Analysis"><svg class="gui-capture" data-gui-view="overview" viewBox="0 0 1480 800" width="1480" height="800" role="img" aria-label="The fitted pattern on Analysis"><title>The fitted pattern on Analysis</title><defs><clipPath id="gui-clip-assistant-result-overview"><rect width="1480" height="800" rx="17.76" /></clipPath></defs><image href="../../assets/gui/assistant/assistant-result.webp?v=abb55fa912c0" data-gui-dark="f86f036593b2" width="1480" height="800" clip-path="url(#gui-clip-assistant-result-overview)" /><rect class="gui-image-frame" width="1480" height="800" rx="17.76" /><path class="is-active" data-gui-region="assistant-result-overview-1" data-gui-area="main" data-gui-parts="[[0,77,832,681]]" d="M1.000 82.000 Q1.000 78.000 5.000 78.000 L827.000 78.000 Q831.000 78.000 831.000 82.000 L831.000 753.000 Q831.000 757.000 827.000 757.000 L5.000 757.000 Q1.000 757.000 1.000 753.000 Z" /><path data-gui-navigation data-gui-area="navigation" data-gui-parts="[[812.359375,0,67.84375,77]]" d="M813.359 5.000 Q813.359 1.000 817.359 1.000 L875.203 1.000 Q879.203 1.000 879.203 5.000 L879.203 72.000 Q879.203 76.000 875.203 76.000 L817.359 76.000 Q813.359 76.000 813.359 72.000 Z" /></svg></a>

    </figure>

</div>

## What it did

It asked for the sample form, the beam mode and radiation, and the wavelength, built the project from the two files, fitted in stages and shared one displacement between La and Ba. It ended at a = 3.890786(37) Å, with La/Ba B iso 0.395(35) Å², Rwp 6.90 % and reduced χ² 1.19, freeing 33 parameters where the tutorial frees 15, and saved the project. Tried with GPT-6-Luna on 2026-12-16; another run can take other steps, so check the result against lesson [3.3. Your first fit](lessons/3.3.md).
