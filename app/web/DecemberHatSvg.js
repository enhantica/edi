// SPDX-License-Identifier: BSD-3-Clause
var decemberHatSvg = (() => {
  function defs(motion, scope) {
    return `<defs>
      <linearGradient id="${scope}-velvet" gradientUnits="userSpaceOnUse" x1="0" y1="-24" x2="8" y2="1">
        <stop stop-color="#ff6a76"/><stop offset=".46" stop-color="#df283e"/><stop offset="1" stop-color="#a61d39"/>
      </linearGradient>
      <linearGradient id="${scope}-fleece" gradientUnits="userSpaceOnUse" x1="0" y1="-6" x2="2" y2="7">
        <stop stop-color="#fff"/><stop offset=".54" stop-color="#fffaf4"/><stop offset="1" stop-color="#ddd4dc"/>
      </linearGradient>
      <linearGradient id="${scope}-contact" gradientUnits="userSpaceOnUse" x1="0" y1="6" x2="0" y2="10.4">
        <stop stop-color="#083b62" stop-opacity=".27"/><stop offset="1" stop-color="#083b62" stop-opacity="0"/>
      </linearGradient>
      <path id="${scope}-shadow-shape" d="${motion.contactShadow}" fill="url(#${scope}-contact)"/>
      <radialGradient id="${scope}-pom" gradientUnits="userSpaceOnUse" cx="-2" cy="-3" r="9">
        <stop stop-color="#fff"/><stop offset=".59" stop-color="#fffaf5"/><stop offset="1" stop-color="#d7ccd7"/>
      </radialGradient>
      <path id="${scope}-pom-shape" d="${motion.pom}" fill="url(#${scope}-pom)" stroke="#d5cbd2" stroke-width=".45"/>
    </defs>`;
  }

  function cloth(pose, scope) {
    return `<use href="#${scope}-shadow-shape"/>
      <path d="${pose.cap}" fill="url(#${scope}-velvet)" stroke="#a61d39" stroke-width=".65" stroke-linejoin="round"/>
      <path d="${pose.fold}" fill="#a61d39" opacity=".5"/>
      <path d="${pose.glint}" fill="none" stroke="#fff1db" stroke-width=".75" stroke-linecap="round" opacity=".38"/>
      <path d="${pose.cuff}" fill="url(#${scope}-fleece)" stroke="#d4cbd2" stroke-width=".45"/>
      <path d="${pose.cuffLight}" fill="none" stroke="#fff" stroke-opacity=".75" stroke-linecap="round" stroke-width=".7"/>
      <use href="#${scope}-pom-shape" x="${pose.pomX}" y="${pose.pomY}"/>`;
  }

  function resting(motion, scope, left, top, diameter) {
    const pose = motion.idleHatPose(0);
    return `<g data-resting-hat aria-hidden="true" pointer-events="none"
        transform="translate(${left} ${top}) scale(${diameter / motion.hatDiameter})">
        ${defs(motion, scope)}
        <g transform="translate(${pose.x} ${pose.y}) rotate(${pose.tilt})">
          ${cloth(pose, scope)}
        </g>
      </g>`;
  }

  return { defs, cloth, resting };
})();
