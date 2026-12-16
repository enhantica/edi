// SPDX-License-Identifier: BSD-3-Clause
.pragma library

function currentIds(frozen) {
    const retired = "pd-neut-cwl_lbco-hrpt_le-bail";
    const oldPawley = "pd-xray-cwl_pbso4-lab_pawley";
    const ids = frozen.app_ids.filter(id => id !== retired).map(id =>
        id === oldPawley ? "pd-xray-cwl_sucrose-11bm" : id
    );
    ids.splice(ids.indexOf("pd-neut-cwl_cosio-d20_2k") + 1, 0,
               "pd-neut-cwl_nio-d20_synthetic", "pd-neut-cwl_ceb6-d20",
               "pd-neut-cwl_ho2banio5-d1b", "pd-neut-cwl_lamn-3t2");
    return ids;
}
