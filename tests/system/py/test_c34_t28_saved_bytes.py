"""gate 5: retain the immutable pre-move byte pins.

Before : raw corpus inputs and saved bytes equalled the old hashes.
After inherited main cf5d5253: reverse only the six declared seed changes,
check/remove exactly one canonical calculator block per saved experiment,
and compare every other byte and the full file inventory to the same pins.
The later manual estimate category has a separately labelled exact byte extension.
"""

import hashlib
import importlib.util
import json
import math
import re
import shutil
import zipfile
from pathlib import Path

import gemmi
import pytest

from tests.fixtures import experiment_blocks
from tests.fixtures.background_estimate import manual_bytes as estimate_bytes
from tests.fixtures.excluded_display.historical_bytes import (
    current_excluded_bytes,
    historical_excluded_bytes,
    retained_hashes,
)
from tests.fixtures.fitting_modes.historical_bytes import historical_analysis
from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.loop_parameter_ids.historical_fit_ids import historical_fit_ids
from tests.fixtures.metadata_transition import (
    example_starts,
    latp_scan,
    retired_source_fields,
    schema_six_inputs,
)
from tests.fixtures.metadata_transition.task_inputs import saved_analysis
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes
from tests.fixtures.project_save.authored_values import restore_frozen_spelling
from tests.fixtures.project_save.carried_results import CASES as CARRIED_CASES
from tests.fixtures.project_save.carried_results import carried_hashes, check_renewed
from tests.fixtures.project_save.computed_columns import check as check_computed
from tests.fixtures.report_units.iucr_reference import saved_record, without_default_rule
from tests.fixtures.report_units.saved_iucr import rounded_pins
from tests.fixtures.table_display import metadata_bytes, stored_id_bytes
from tests.fixtures.weight_fractions.single_phase_bytes import historical_single_fraction
from tools.testing.project_fixtures import fixed_source_path

# SHA-256 of each complete path-to-SHA-256 map from the raw Git blobs in
# edi 2b1b631f5 and the linked crysta 2f5fbbb26. Paths are relative to the
# project, including the linked LATP data, and the map uses sorted compact JSON.
# fmt: off
COMMITTED_SOURCE_PINS = {
    'corpus:background-cecoal/project':
        '35bc670516b1af63a183a7b23614c2b8b6f0c811120ab9ebff4e15922dd02767',
    'corpus:background-lab6/project':
        '5e26875b254ba381a4d775aa204ec6ff8d869a29920d945b3b13d5320e91790b',
    'corpus:background-pearl/project':
        '1154a0a43213213841939f02e7fb77a7ab8d181c2ea43f010b21ac98701066d3',
    'corpus:beer-ferrite-austenite/project':
        '449623a4a8aa22c51d8c9b7d778087547ccd7b374405d54e2d3e1abf5b0f24fc',
    'corpus:constraint-covariance/project':
        '38fe5af4c51be8f21394d871acd871ae7043d3645dcf06f4e66b2771878a72d2',
    'corpus:cosio-d20-s1/project':
        '966a0850286322e3ff252697a914d5cb5b0f232500fa07edea6ad79ac4851b5f',
    'corpus:cosio-d20-s4/project':
        'b450858274664afce416edcb904cfde1c634f6d48a68e9b308d68888319d1610',
    'corpus:cosio-d20-scan-3f/project':
        'dac863e54c956867611e983814ec9f899c0e9828efdb1a45469a139878a3a681',
    'corpus:lab6-echidna-fcj/project':
        'e68aa775abbab555ca77be94a7f14542383f766744cbc1a1cb9385105d0529ab',
    'corpus:lam7o3-p021/project':
        '648c06478121d1cda6997bfec7d1c00b039128b90446b8288f18d3652dcf7e8d',
    'corpus:lbco-hrpt-s2/project':
        '3dc399b088a9d7ac76daf35a04bd5f75fb7de0daee0e62ac66b46dd58b052f7d',
    'corpus:lbco-hrpt-s4/project':
        '5bd0997e201c363999b3fb7787259b22658c1cae8af44ccbfbb53274110e7927',
    'corpus:lif-xray-s1/project':
        'b8d51197b1ac21ddae4349e12b4a21b3b46d5792fa8e657b5fa8137a0bcc5297',
    'corpus:multiphase-scales/project':
        '81fe6e9dddad6432ecca21e26523478b65b13ed35a13a811c9637fdf92a67ab9',
    'corpus:ncaf-wish-2bank-s3/project':
        'e3e1b828b418b64d683319f5c03e62577b16745a1d30724063324ffb1f6a37e4',
    'corpus:ncaf-wish-3bank-s5/project':
        'd323de7aae695f5e5e8bedbda67ea7734df1fde5965e67facacc0d05c7afc05a',
    'corpus:si-sepd-ikeda-carpenter/project':
        '4fb54059632e94abab7a41ee8b3961d0ab784b0b97b3ff043968bff05e95239a',
    'corpus:si-sepd-s2/project':
        'db787536b1bf95195e89f79f1bc520f361f430e32b73e1a31107c3f31d19d42f',
    'corpus:si-sepd-s5/project':
        '9c76ea95ea4f7d97037567c0841d0a636f6f5920dff667b8829a0ed0891436f7',
    'corpus:single-crystal-cwl-pr2nio4-basic/project':
        'f26a81d7733552694a6a97c9ec0a392186de0ad4fe12cc1d07365c6d499d43ec',
    'corpus:single-crystal-cwl-tbti-anisotropic-adp/project':
        '9f551b76adaeb9812cf95076063b4961cb40209b94992e35344e6ae768316e95',
    'corpus:single-crystal-cwl-tbti-basic/project':
        '8b9ccfe758d5111f36461dbdeab0f8a6423dcef709b8d4ee611ae4625c0bd443',
    'corpus:single-crystal-joint-larson/project':
        '19d1ec672710cc9a7d1bf13c79cee81161bca61ce22c9c357022e5ecb2962706',
    'corpus:single-crystal-page-cwl-pr2nio4-basic/project':
        '9a325467ecec7ddcdfb1977ffa65b5f7d8a01fa0d684a906046679cd8cf16cba',
    'corpus:single-crystal-page-cwl-tbti-anisotropic-adp/project':
        '076207661bed85648de8b859ae7a11dcb8bfd7cf2c4ace0a4412a2d91e32d8b3',
    'corpus:single-crystal-page-cwl-tbti-basic/project':
        '6fcde09dd527ea67455d2a47a3811e94c9264b058cfd3040c7b8342d1f18294f',
    'corpus:single-crystal-page-cwl-tbti-isotropic-extinction/project':
        '52a1edce28a7f7707813c0f51eea1d07b163891813c81d9eaaac32c079eb49e5',
    'corpus:single-crystal-page-tof-taurine-basic/project':
        '21028850e5c64f8faed88d274e6644fd9536bef0fa5c71c4c506d1f66565ffde',
    'corpus:single-crystal-senju-taurine-converged/project':
        'b2c1d437c9adb81500e5b27b9a9a3b2aa6593335eaf141898c0573d92294d6af',
    'corpus:single-crystal-tof-taurine-basic/project':
        'dc7dfc5fb7c1bdcae9545389f0132b873575053ef2f3ed7fb65ef54f4196c047',
    'corpus:yap-spodi-3k/project':
        '11b95b10bfd82d7ec439307af585dd55dedbb2378a34adae9f3253f1cd57ad73',
    'repo:docs/user/cli/pd-neut-cwl_ceb6-d20/project':
        'b109650c8548d55dbff7050fd96b2cf0a1b3fc511f86bde45de9fab11f1c72b5',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20/project':
        '1d325804743c05683e019303ec1f83639d86897bb2085d9d570f536cf34316fd',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_2k/project':
        'b98ec90951f340271fa1277fda60084628b9fe4f3f916f5ccc91610b093fcfe0',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_parametric/project':
        '0f53560f512af1ed195d28699a5463419da24d0c6ea6cb48159a6cc69b5a917b',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project':
        '17968e08be13f7d8a928f3a997864d5e25f66c7b7c468b6bd7935ff99bc95c22',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-213f/project':
        '81f7e31804cf16f23223969fd83e11fe5e724b0baeb387b150018c7416b975b5',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-324f/project':
        'edfb5d162557c0d0d2108509bd0a72b2c69f88613e7707ac604d40a22a8d9541',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project':
        '7af34b594ed912f9d95d483ed046202da15eb77b811aeeaab7c686487a0a0321',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan/project':
        '2326951d6fe3d45fd04a0cf23a360602ad1eccfce603736e904cac5709e3b405',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_start-1/project':
        '6b37e0db2d145e3ed499173d959e8246d766d67dd4eef148871ac1e47303efa3',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_start-4/project':
        'be4dc817ed27f23b39492b42015364f5be0c8c1905ae03fec9f9aa38b53f93c7',
    'repo:docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project':
        '7951743db93ca2215ef9b593c9b64e9de2d32ad4d5fe931ac0db7c4e612bd541',
    'repo:docs/user/cli/pd-neut-cwl_hs-hrpt/project':
        'df85a3048d19809de88aa10d4e904113e6d48eebc904be5e11845e51a6de2cf2',
    'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project':
        '238aadf71abc228f6488be97f3a70350034af530edcaf7a857b73c39d6742e92',
    'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project':
        'fb1f000e68f8c74043a2b58170cd0d20f69bc8b543642cc7be0f0c4370714a40',
    'repo:docs/user/cli/pd-neut-cwl_lab6-echidna_fcj-asymmetry/project':
        '141fed23abed35c2bbadfd71b81cf57532888c8acc78db2c9580f6cdf2eeae28',
    'repo:docs/user/cli/pd-neut-cwl_lamn-3t2/project':
        'a3df6ec86433b234692b38f531688301e04b2a67ceb62eb3a1f4589808e5f136',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt/project':
        '14abf582ed47aa1ce11a6a864e97d4a80074c390a1b8cdc4f35a2b242b40b312',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt_le-bail/project':
        '88f7bf69b5dcdea8b861bd0db6e6a112e0bd90e07bd919f1b64d5cb30a06c6e9',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project':
        '74ed21a89c62907a28d06d0aadb7029df50d2bdcdd9df8c7baa5c3474141215f',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt_start-2/project':
        '7126256dcf2786231d2c3ebc67facde5428e12750781dceee380fac948501bcc',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt_start-4/project':
        '39aef39433207c2bcbb5dd90029c912a6258101427784be4e13c80a801dd9879',
    'repo:docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project':
        '942ccce4c1be208923b5e00f4034d866555ad3b4b2fd4975e98213e1ccb36c33',
    'repo:docs/user/cli/pd-neut-cwl_lbco_simulation/project':
        'f38dd47fdcdbe6f3cce2e81f967fc45df42638106184d269f28e08105e1a6bbb',
    'repo:docs/user/cli/pd-neut-cwl_lmo-echidna/project':
        'e9698fd75853294aaaed8000892f65fdba0d0e5ae36f2ed037457220b508a300',
    'repo:docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project':
        '376c518317b39142b2ec0e2dad7a38499322e5534ef119cab8d2aceaa5680a89',
    'repo:docs/user/cli/pd-neut-cwl_pbso4_beba-asymmetry/project':
        'a061b26ec780220410b0ce50609d0607e922d519e4b85b56586124f5e43941b9',
    'repo:docs/user/cli/pd-neut-cwl_y2o3-spodi/project':
        'efb3064fd9d0f95e6f9de9266765de8f7578fadb9e76ea02f1be77083fc006e0',
    'repo:docs/user/cli/pd-neut-cwl_y2o3_beta-adp/project':
        '9f4ed35b04fe3439026d9b3d91f5716106b1801c054a04513e824ccc5bae7aa3',
    'repo:docs/user/cli/pd-neut-cwl_yalo3-al2o3-spodi/project':
        'db69867788a83a0f3455a3136a621be16703229c1306e91bf10c8a48e76f128e',
    'repo:docs/user/cli/pd-neut-cwl_yap-spodi_3k/project':
        'cd97898ea2747b691f826f24b0908b2cbb14eb474298044d9660d25e67255057',
    'repo:docs/user/cli/pd-neut-tof_cecoal-polaris/project':
        'aaf1df472bdd50a88a3ac7c7185b94cc2f03f4e74e120b17112e82d200875e88',
    'repo:docs/user/cli/pd-neut-tof_cecoal-polaris_chebyshev/project':
        '964209c8c3b052ba7935e2c8b2a8f913d053a5607f4a4dd34456667acadc518d',
    'repo:docs/user/cli/pd-neut-tof_ceo2-pearl/project':
        '024ca793b0884de052a3c6cf7192c1cf6c6aecb1a64bba3dce8caa5d3e50632c',
    'repo:docs/user/cli/pd-neut-tof_ceo2-pearl_polynomial/project':
        '381a1a4a654029440cedf07ff03d30e7c2c691958f89b73323eaa8cf18329a43',
    'repo:docs/user/cli/pd-neut-tof_diamond-dream_basic/project':
        '49cd52de84fbde0d016ecd712a284921015ad999f2c55e46533b0506d6519de0',
    'repo:docs/user/cli/pd-neut-tof_diamond-dream_mcstas/project':
        '3d41332e74c904842ddd0f35e7ba139675c14ac442ee942600d8c186d34dd866',
    'repo:docs/user/cli/pd-neut-tof_fe_pseudo-voigt/project':
        'd2d725923789c49e09bdcef60eb8568ac45b98a4fd64559be326d3462a59e3a0',
    'repo:docs/user/cli/pd-neut-tof_ferrite-austenite-beer/project':
        'c247eb5b1e22e17b5a2c2e0d0b0fef0d444781914ee82e5e7f8267bb1d2bc7a4',
    'repo:docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project':
        'da7d661e1dd0a7b83a83069fe5556f289f8720bb4e01ec4477f940af3d58e04e',
    'repo:docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project':
        '5a030b9b4ea0dda3962516f79fe1e41a48c6d50b044ecf1e606eaee6a686521d',
    'repo:docs/user/cli/pd-neut-tof_lamn-pol-str/project':
        '04da5a4f4570521b625eb60cadcc1ce46e407bc82a4c7906e325d7049ea2a5b3',
    'repo:docs/user/cli/pd-neut-tof_lbco-si-mcstas/project':
        'd5f562bfc6948c724814a72ab441fc96a4c055e1083bb30f03c4b3bc8213c097',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project':
        '696942d4183d727c066550ed8d282f0b072f885f12968519824859e1b0184740',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-3bank_start-5/project':
        'd33f02da51fa99d8aedd7c239f5b31f2c1f611f16a281fa30be846a0e90792d3',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project':
        '1574a5b295e636b6b644e752af354194b652461fd6aa1250f4496af5743d2722',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project':
        'dbb9a5f9f8442dd27226a443d99a3415f3ac361cf4382710c89bccd3d0e6541f',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-fullprof/project':
        '1485ca288b2f313cff64fc676dcf2775fd291eff05b7962f3b28e663c9340fcd',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_synthetic-100p/project':
        '1ec0e099e67a02593b3cc28b284f689a49ac25c3d830bcd798222760b15611d0',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish/project':
        '193424f2e549a4494034146de745ad993e6f9bc9bd4c0be87fd1589c9348abd1',
    'repo:docs/user/cli/pd-neut-tof_si-sepd/project':
        'c2c3ba35b24c6bea81a62ebe27648ee1a6f687bad80fe8c68aac8706d09d6870',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project':
        '2c8eb0e66337b1bc6f558b43f99d4891f5dd7f695097e5823c1ce48efb019637',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-2/project':
        '62f67ef98458d38cc8e5a782daf5e75d3451518c25016baace85ea8f2fa92ff3',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-5/project':
        '8b256f9e83d382cb3d6681b3cd3dd18b957419d4bbef21a109cf0219b0646fbe',
    'repo:docs/user/cli/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project':
        '430d4bcb2b20f60ba537693482501b901409ec70ed2967f48d2997ff68844517',
    'repo:docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project':
        'ac5ee3061db5e4d8705aafcdb193e3be076ddfc6be46bde9b3080b4ddfa7892d',
    'repo:docs/user/cli/pd-xray-cwl_ceo2-round-robin/project':
        '0d9797bf5a336f7939cd9499c19ec547d5db9cd460d2f6b4e1ebfed9913b7b3a',
    'repo:docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project':
        'fcf59946fd3eaa62ae582e1ccd550ef9aa3c11bcc8699c95f401be233bc2d750',
    'repo:docs/user/cli/pd-xray-cwl_lam7o3-p021/project':
        '725401500104bc075d2d1d7014118159c2003cbc54c1cb6aa3cc949c6399735b',
    'repo:docs/user/cli/pd-xray-cwl_latp-bm01_scan/project':
        '2e9d5b17d919fece1ef78faac2c16c288523d1672a1ce02f857368984c9082f3',
    'repo:docs/user/cli/pd-xray-cwl_latp_scan-4f/project':
        'a722b2c4c42d05a040b85807bda6c7c8152ea56f1c830364c9544f70ecb1c2c4',
    'repo:app/examples/pd-xray-cwl_lif/project':
        '68b529afee29ac23e64b99107a7fa02d1748aae07ffe29f87488756b0bc5a1f8',
    'repo:docs/user/cli/pd-xray-cwl_lif_single/project':
        'cc20a3813aa92779f670f944dcad0501b059ae8a573ee72893c19148f55188fd',
    'repo:docs/user/cli/pd-xray-cwl_pbso4-lab/project':
        '56c4a5f02c3bb8c3a1a87388c8575360b517670273b59903a4d93302ac9715b8',
    'repo:docs/user/cli/pd-xray-cwl_pbso4-lab_pawley/project':
        '8637e7c8771dc474cecb68891e6719387a7c2d34bba13a84eca228c7e7de0eca',
    'repo:docs/user/cli/pd-xray-cwl_pbso4-lab_round-robin/project':
        '0e64add2fa8012a5f524647584b4f1064e5d6882e8acbdafb642383b181bc452',
    'repo:docs/user/cli/pd-xray-cwl_sucrose-11bm/project':
        'f03d886a0f365d1e2a0186925f64346aad497c36e3d2e622c4a75f6b03bcd98b',
    'repo:docs/user/cli/sc-neut-cwl_cosio-heidi/project':
        '34f83b69a12cc263d0928bfcb0a8397a3d367da6c07285375fa13c9dc054eec7',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2/project':
        '5ce20432e6f5963950bbb95fec96339c0ad790f30127a837b263a6d5fe88a82e',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2_basic/project':
        '1960cb71aeaa24e80087fe759b96a6a411c8c8e7aed718fdaa719099c3ab2dff',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project':
        '2798316876d906de5d84691504506892dfcae5520f6f1f45a15096571b144658',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_anisotropic-adp/project':
        'c042c6f54c5dcabcb8c6f3de5dd4be8452c7d7ccb1381755876a80382ccbf2c3',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_basic/project':
        'a62e50363860d1078975502f04eb77bf6da96b856ef995e065503a0d31bb8903',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_exclusions/project':
        '48ef6e34757717a949bfbb60d7ccb8aa11871e63a4b1d76a5b4e61736f4cb6d9',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction/project':
        'c61abf8a31f813f1c683e2d9446c4022a0de1739207d23ca06ffb3290c3c17a7',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_simulation/project':
        '8f8b5a002f29e28d836cf0615da08ce4c08ebcfe7ce04b1bfc4a0e50d0e96170',
    'repo:docs/user/cli/sc-neut-tof_taurine-senju/project':
        '03300517c1b7a44d198ecf2d33a39da3671a861543db1bb5adb39726b4a57a93',
    'repo:docs/user/cli/sc-neut-tof_taurine-unknown_basic/project':
        '263e8ff94d91a5d5a00afb54c8aad20f5b5792a082f0e3fd7e1f788b04b7a9e8',
    'repo:docs/user/guides/srco2fe16o27-joint-refinement/seed':
        'd14de0dc8d1facda410b4b37e0efe94e54d9c09fad65916d2a442773dddfa7dd',
}
# fmt: on

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/c34_t28_baseline'
BASELINE = json.loads((FIXTURE / 'saved-bytes.json').read_text())
SPEC = importlib.util.spec_from_file_location('c34_bytes', FIXTURE / 'generate_bytes.py')
REFERENCE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(REFERENCE)
EXTENSION = json.loads(
    (ROOT / 'tests/fixtures/c15_t2_polarization/regression-pins.json').read_text()
)

RELATIONS = json.loads((ROOT / 'tests/fixtures/constraint_expressions/byte-pins.json').read_text())
INPUT_TRANSITIONS = json.loads(
    (ROOT / 'tests/fixtures/project_save/input-transitions.json').read_text()
)
REVIEWED_INPUT_EDITS = INPUT_TRANSITIONS['reviewed_edits']
REVIEWED_PROJECT_EDITS = INPUT_TRANSITIONS['reviewed_project_edits']
ADMITTED_CASES = INPUT_TRANSITIONS['introduced']
ASSEMBLY_SEEDS = INPUT_TRANSITIONS['assembly_seeds']
NCAF_RELATION_CASES = {case for case in RELATIONS['cases'] if 'ncaf-wish' in case}
SI_TIED_CASES = {
    'corpus:si-sepd-s2/project',
    'corpus:si-sepd-s5/project',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-2/project',
    'repo:docs/user/cli/pd-neut-tof_si-sepd_start-5/project',
}
TOF_POSITION_CASES = SI_TIED_CASES | {
    'corpus:ncaf-wish-2bank-s3/project',
    'corpus:ncaf-wish-3bank-s5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-3bank_start-5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project',
    'repo:docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-fullprof/project',
}
NEW_FIXED_POINTS = {
    **BASELINE.get('post_feature_fixed_points', {}),
    **ADMITTED_CASES,
    **{case: row['after'] for case, row in INPUT_TRANSITIONS['cases'].items()},
}
ADDED_FIXED_POINTS = {
    'corpus:lam7o3-p021/project',
    'corpus:single-crystal-joint-larson/project',
    'corpus:single-crystal-senju-taurine-converged/project',
}
SINGLE_CRYSTAL_FIXED_POINTS = {
    'repo:docs/user/cli/sc-neut-tof_taurine-unknown_basic/project',
    'corpus:single-crystal-page-cwl-tbti-isotropic-extinction/project',
    'corpus:single-crystal-page-tof-taurine-basic/project',
    'corpus:single-crystal-tof-taurine-basic/project',
    'corpus:single-crystal-page-cwl-pr2nio4-basic/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_basic/project',
    'corpus:single-crystal-cwl-tbti-anisotropic-adp/project',
    'corpus:single-crystal-page-cwl-tbti-anisotropic-adp/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_anisotropic-adp/project',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2/project',
    'repo:docs/user/cli/sc-neut-cwl_pr2nio4-5c2_basic/project',
    'corpus:single-crystal-cwl-tbti-basic/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi/project',
    'corpus:single-crystal-cwl-pr2nio4-basic/project',
    'repo:docs/user/cli/sc-neut-tof_taurine-senju/project',
    'repo:docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction/project',
    'corpus:single-crystal-page-cwl-tbti-basic/project',
}


def restored_source(source, tmp_path):
    restored = metadata_bytes.restore(source, tmp_path / 'descriptive-input')
    if REFERENCE.hashes(restored) != REFERENCE.hashes(source):
        old_saved, new_saved = tmp_path / 'descriptive-old', tmp_path / 'descriptive-new'
        control = metadata_bytes.description_control(
            source, restored, tmp_path / 'description-only'
        )
        REFERENCE.observe(control, old_saved)
        REFERENCE.observe(source, new_saved)
        metadata_bytes.check_saved(source, old_saved, new_saved)
    else:
        restored = source
    return current_source(restored, tmp_path)


def current_source(source, tmp_path):
    changes = {}
    for path in (source / 'experiments').glob('*.edi'):
        authored = path.read_bytes()
        if authored.startswith(b'data_') and b'\ndata_' in authored:
            changed = b'\n'.join(
                current_excluded_bytes(f'experiments/{name}.edi', bank)
                for name, bank in experiment_blocks.unpack(authored).items()
            )
        else:
            changed = current_excluded_bytes('experiments/' + path.name, authored)
        if changed != authored:
            changes[path.name] = changed
    if not changes:
        return source
    destination = tmp_path / 'current-input'
    shutil.copytree(source, destination)
    for name, contents in changes.items():
        (destination / 'experiments' / name).write_bytes(contents)
    return destination


def historical_copy(source, destination):
    shutil.copytree(source, destination)
    for path in (destination / 'experiments').glob('*.edi'):
        path.write_bytes(historical_excluded_bytes('experiments/' + path.name, path.read_bytes()))
    return destination


def historical_input_hashes(source, *, excluded=False):
    result = REFERENCE.hashes(source, excluded=excluded)
    analysis = source / 'analysis/analysis.edi'
    if analysis.is_file():
        result['analysis/analysis.edi'] = hashlib.sha256(
            historical_fit_ids(source, analysis.read_bytes())
        ).hexdigest()
    return result


def grouped_bank_copy(project, destination, authored_file):
    if authored_file is None:
        return project
    packed = project / 'experiments' / authored_file.name
    if not packed.is_file():
        return project
    assert sorted(packed.parent.rglob('*.edi')) == [packed], (
        'The grouped experiment must be the only physical experiment file'
    )
    authored = experiment_blocks.unpack(authored_file.read_bytes())
    blocks = experiment_blocks.unpack(native_edi_bytes(packed.read_bytes()))
    assert tuple(blocks) == tuple(authored), (
        'The packed experiment must preserve every authored bank identity and its order'
    )
    shutil.copytree(project, destination)
    (destination / 'experiments' / packed.name).unlink()
    for bank, block in blocks.items():
        (destination / 'experiments' / f'{bank}.edi').write_bytes(
            experiment_blocks.historical_bank_bytes(block, packed.stem)
        )
    return destination


def historical_si_cell_spelling(legacy):
    path = legacy / 'structures/si.edi'
    data = path.read_bytes()
    assert data.splitlines().count(b'_cell.length_a 5.4310(10)') == 1, (
        'The Si cell leader must retain its authored length and rounded uncertainty'
    )
    for axis in (b'b', b'c'):
        field = b'_cell.length_' + axis
        assert data.splitlines().count(field + b' 5.4310') == 1, (
            'Tied Si lengths keep the same decimal places as the leader without an uncertainty'
        )
        data = data.replace(field + b' 5.4310\n', field + b' 5.431\n', 1)
    path.write_bytes(data)


def historical_tof_positions(authored, saved):
    tag = '_data.time_of_flight'
    original = list(gemmi.cif.read_file(str(authored)).sole_block().find_values(tag))
    written = list(gemmi.cif.read_string(saved.decode()).sole_block().find_values(tag))
    assert original and written == original, (
        'ADR-0017 preserves every authored TOF position spelling in its original row'
    )
    table = re.search(
        rb'(?m)^_data\.time_of_flight\n(?:_data\.[^\n]+\n)*(?P<rows>(?:[+-]?\d[^\n]*\n)+)', saved
    )
    assert table is not None, 'The saved measured loop begins with its TOF position column'
    rows = table['rows'].splitlines(keepends=True)
    assert [row.split(maxsplit=1)[0].decode() for row in rows] == written, (
        'The legacy byte projection must reach exactly the measured TOF tokens'
    )
    projected = []
    for row in rows:
        token = row.split(maxsplit=1)[0]
        legacy = token.rstrip(b'0').rstrip(b'.') if b'.' in token else token
        projected.append(legacy + row[len(token) :])
    return saved[: table.start('rows')] + b''.join(projected) + saved[table.end('rows') :]


def observe_legacy_pin(
    source,
    destination,
    *,
    calculator=False,
    order_reference=None,
    authored_banks=None,
    case=None,
):
    destination.parent.mkdir(parents=True, exist_ok=True)
    REFERENCE.observe(source, destination, calculator=calculator and authored_banks is None)
    if authored_banks is not None and (source / 'experiments' / authored_banks.name).is_file():
        assert (destination / 'experiments' / authored_banks.name).is_file(), (
            'Saving a grouped experiment must retain its authored physical file'
        )
    source = grouped_bank_copy(source, destination.with_name('input-banks'), authored_banks)
    destination = grouped_bank_copy(
        destination, destination.with_name('saved-banks'), authored_banks
    )
    legacy = stored_id_bytes.ordinal_copy(
        source, destination, destination.with_name('ordinal-pin')
    )
    for path in (legacy / 'experiments').glob('*.edi'):
        restored = historical_single_fraction('experiments/' + path.name, path.read_bytes())
        if case in NCAF_RELATION_CASES:
            original = (source / 'experiments' / path.name).read_bytes()
            if case.startswith('corpus:'):
                original = historical_corpus_absorption(original)
            restored = retired_source_fields.saved_fixed_zero_absorption(restored, original)
        if case in TOF_POSITION_CASES:
            restored = historical_tof_positions(source / 'experiments' / path.name, restored)
        path.write_bytes(restored)
    analysis = legacy / 'analysis/analysis.edi'
    if analysis.is_file():
        analysis.write_bytes(
            historical_analysis(
                source,
                historical_fit_ids(
                    source,
                    saved_analysis(historical_fit_membership(analysis.read_bytes()), source),
                ),
            )
        )
    if case in SI_TIED_CASES:
        historical_si_cell_spelling(legacy)
    if case in {
        'corpus:cosio-d20-scan-3f/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-324f/project',
    }:
        view = b'_structure_view.show_moments true'
        record = legacy / 'project.edi'
        contents = record.read_bytes()
        assert metadata_bytes.records(
            (source / 'project.edi').read_bytes(), {'_structure_view.show_moments'}
        ) == {'_structure_view.show_moments': 'true'}, (
            'ADR-0078 saves the explicit magnetic moment view declaration'
        )
        assert contents.count(view + b'\n\n') == 1, (
            'The saved project declares the authored moment view exactly once'
        )
        record.write_bytes(contents.replace(view + b'\n\n', b'', 1))
    if not calculator:
        record = legacy / 'project.edi'
        record.write_bytes(without_default_rule('project.edi', record.read_bytes()))
    return (
        REFERENCE.saved_hashes(legacy, order_reference=order_reference)
        if calculator
        else REFERENCE.hashes(legacy, order_reference=order_reference)
    )


#  projects postdate the immutable  pre-move source closure.
# Their serialization is checked by a second-save fixed point, never a rewritten old pin.
POLYNOMIAL_CASES = [
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project',
    'repo:docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project',
    'corpus:beer-ferrite-austenite/project',
    'corpus:yap-spodi-3k/project',
    'repo:docs/user/cli/pd-neut-cwl_yap-spodi_3k/project',
    'corpus:background-cecoal/project',
    'corpus:background-lab6/project',
    'corpus:background-pearl/project',
    'corpus:lam7o3-p021/project',
    'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project',
    'repo:docs/user/cli/pd-neut-tof_cecoal-polaris_chebyshev/project',
    'repo:docs/user/cli/pd-neut-tof_ceo2-pearl_polynomial/project',
]


# New relation data keeps its own fixed-point witness and never replaces an old pin.
RELATION_CASES = ['corpus:constraint-covariance/project']
FCJ_CASES = ['corpus:lab6-echidna-fcj/project']

# New CLI subjects retain all source bytes and the complete second-save fixed point;
# they do not replace or regenerate any historical serialization pin.
ADP_AND_SCAN_CASES = [
    'repo:docs/user/cli/pd-neut-cwl_y2o3_beta-adp/project',
    'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project',
]


def test_saved_byte_inventory_covers_every_current_cli_and_corpus_project(tmp_path):
    # Before: all inputs existed before the move. After : preserve
    # every old witness, with separately labelled post-feature LiF pins.
    additions = {'corpus:lif-xray-s1/project'}
    if REFERENCE.PACKAGE == 'edi':
        additions.add('repo:docs/user/cli/pd-xray-cwl_lif_single/project')
    assert set(EXTENSION['cases']) == additions, '/ only new LiF projects use post-feature pins'
    assert additions.isdisjoint(BASELINE['cases']), (
        '/ no old byte witness is replaced by a post-feature pin'
    )
    catalogue = json.loads(
        (ROOT / 'tests/fixtures/example_catalogue/catalogue-selection.json').read_text()
    )['cases']
    current_cases = {'repo:docs/user/cli/' + row['id'] + '/project' for row in catalogue}
    assert set(NEW_FIXED_POINTS) == current_cases | {
        'repo:docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project',
        'repo:docs/user/cli/pd-neut-cwl_cosio-d20_scan/project',
        'repo:docs/user/cli/pd-neut-tof_diamond-dream_mcstas/project',
        'repo:docs/user/cli/pd-xray-cwl_latp_scan-4f/project',
        'repo:docs/user/cli/pd-xray-cwl_lif_single/project',
        'repo:docs/user/cli/pd-xray-cwl_pbso4-lab_round-robin/project',
    } | SINGLE_CRYSTAL_FIXED_POINTS | {
        'corpus:multiphase-scales/project'
    } | ADDED_FIXED_POINTS | set(ADMITTED_CASES), (
        'every declared extended or new X-ray input retains its separate complete byte witness'
    )
    assert set(NEW_FIXED_POINTS).isdisjoint(BASELINE['cases']), (
        'a new project invariant cannot replace any old serialization oracle'
    )
    inputs = REFERENCE.inputs()
    for case, row in ASSEMBLY_SEEDS.items():
        assert (ROOT / row['builder']).is_file(), (
            'Each pre-assembly seed has its declared data assembly route'
        )
        assert REFERENCE.hashes(inputs[case]) == row['input_sha256'], (
            'The pre-assembly seed retains its complete input bytes for the guide builder'
        )
    assert set(inputs) == (
        set(BASELINE['cases'])
        | set(ASSEMBLY_SEEDS)
        | additions
        | set(POLYNOMIAL_CASES)
        | set(ADP_AND_SCAN_CASES)
        | set(FCJ_CASES)
        | set(NEW_FIXED_POINTS)
        | (set(RELATION_CASES) & set(inputs))
    ), (
        ' I22 every project must retain its pre-move byte witness, labelled '
        ' LiF pin or explicit  serialization fixed-point witness; '
        'or a declared relation/FCJ-corpus fixed point; no unknown project may be omitted'
    )
    assert_committed_source_inventory(inputs)
    expected_cases = {
        'corpus:cosio-d20-scan-3f/project',
        'corpus:ncaf-wish-3bank-s5/project',
        *(
            'repo:docs/user/cli/' + name + '/project'
            for name in (
                'pd-neut-cwl_cosio-d20_scan-3f',
                'pd-neut-cwl_cosio-d20_scan-324f',
                'pd-neut-tof_ncaf-wish-3bank_start-5',
                'pd-neut-tof_ncaf-wish-5bank_start-5',
                'pd-neut-tof_ncaf-wish-5bank_start-fullprof',
            )
        ),
    }
    assert set(RELATIONS['cases']) == expected_cases, (
        'the byte extension must apply only to the seven declared model changes'
    )
    # Closed-form controls for the only inherited-byte mapping, independent of
    # the engine. Both input and output must refuse a missing, duplicate,
    # unsupported, or additional calculator declaration.
    experiment = tmp_path / 'experiments/d20.edi'
    experiment.parent.mkdir()
    ordinary = b'data_d20\n\n_peak.broad_gauss_u 0.125\n'
    canonical = b'_calculator.type crysta\n\n'
    experiment.write_bytes(ordinary + canonical)
    expected = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical.replace(b'crysta', b'cryspy'))
    legacy = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.legacy_input_hashes(tmp_path, 'corpus:cosio-d20-s1/project') == legacy, (
        ' I22 the inherited seed mapping preserves every non-calculator input byte'
    )
    for declaration in (
        b'',
        canonical * 2,
        canonical.replace(b'crysta', b'other'),
        canonical + b'_calculator.extra 0.375\n',
    ):
        experiment.write_bytes(ordinary + declaration)
        with pytest.raises(AssertionError, match=' I22'):
            REFERENCE.legacy_input_hashes(tmp_path, 'corpus:cosio-d20-s1/project')
        with pytest.raises(AssertionError, match=' I22'):
            REFERENCE.saved_hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.hashes(tmp_path) == expected, (
        ' I22 calculator controls restore their independent supported input'
    )
    experiment.write_bytes(ordinary)
    old_saved = REFERENCE.hashes(tmp_path)
    experiment.write_bytes(ordinary + canonical)
    assert REFERENCE.saved_hashes(tmp_path) == old_saved, (
        ' I22 removing the required calculator block preserves every old output byte'
    )
    record = tmp_path / 'project.edi'
    rule = b'_su_format.rule iucr_99\n'
    record.write_bytes(canonical + rule)
    assert (
        REFERENCE.saved_hashes(tmp_path)['project.edi'] == hashlib.sha256(canonical).hexdigest()
    ), (
        'Calculator-like bytes outside experiments survive '
        'the checked two-digit default declaration'
    )
    for setting in (
        b'',
        rule * 2,
        rule.replace(b'iucr_99', b'iucr_19'),
        rule + b'_su_format.extra invalid\n',
    ):
        record.write_bytes(canonical + setting)
        with pytest.raises(AssertionError, match=r'default|s\.u\.'):
            REFERENCE.saved_hashes(tmp_path)
    record.write_bytes(canonical + rule)
    experiment.write_bytes(ordinary.replace(b'0.125', b'0.126') + canonical)
    assert (
        REFERENCE.saved_hashes(tmp_path)['experiments/d20.edi'] != old_saved['experiments/d20.edi']
    ), ' I22 a non-calculator change still refuses the retained output oracle'
    check_excluded_transition()
    axes = (
        b'_background.origin 40111.8789123\nloop_\n_background.id\n'
        b'_background.position\n_background.intensity\npoint 40111.8789 1.23456789()\n'
        b'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        b'1 66503.6875 132603.0938\n'
    )
    assert saved_record(axes) == axes.replace(b'1.23456789()', b'1.23457()'), (
        'Independent saved-token projection rounds model parameters while retaining '
        'exact anchor abscissae, exclusion boundaries and basis settings'
    )


def check_excluded_transition():
    d = 1.54 / (2 * math.sin(math.radians(15)))
    header = (
        b'_instrument.setup_wavelength 1.54\nloop_\n_data.two_theta\n'
        b'_data.d_spacing\n_data.intensity_meas\n_data.intensity_calc\n'
        b'_data.intensity_bkg\n_data.calc_status\n'
    )
    row = f'30 {d:.17g} 123 . . excl\n'.encode()
    included = b'31 2.9 124 125 126 incl\n'
    modern = header + row + included
    legacy = header + b'30 0. 123 0. 0. excl\n' + included
    assert historical_excluded_bytes('experiments/d20.edi', modern) == legacy, (
        'ADR-0096 historical comparison changes only the three authorized excluded tokens'
    )
    assert (
        historical_excluded_bytes(
            'experiments/d20.edi', current_excluded_bytes('experiments/d20.edi', legacy)
        )
        == legacy
    ), 'The copy-only current-input conversion retains the complete original byte pin'
    with pytest.raises(ValueError, match='Only old excluded zeros'):
        current_excluded_bytes(
            'experiments/d20.edi', legacy.replace(b'0. 0. excl', b'7.75 0. excl')
        )
    for damaged in (
        row.replace(f'{d:.17g}'.encode(), b'9.75'),
        row.replace(b'. . excl', b'0. . excl'),
    ):
        with pytest.raises(ValueError, match=r'conversion|dots'):
            historical_excluded_bytes('experiments/d20.edi', header + damaged + included)
    for damaged in (
        modern.replace(b'123', b'124'),
        modern.replace(b'125', b'127'),
        modern + b'# changed companion byte\n',
    ):
        assert historical_excluded_bytes('experiments/d20.edi', damaged) != legacy, (
            'The excluded-cell transition cannot mask measured, included or unrelated byte changes'
        )


def assert_saved_projection(source, tmp_path, previous, case, record_property):
    order_reference = carried_hashes(previous, case)
    ordinary = observe_legacy_pin(
        source,
        tmp_path / 'saved',
        calculator=True,
        order_reference=order_reference,
        authored_banks=experiment_blocks.packed_experiment(
            ROOT / fixed_source_path(case.removeprefix('repo:'))
        ),
        case=case,
    )
    # Both historical views concern the same written bytes. A second identical
    # load/save supplies no extra witness; project those bytes through each policy.
    converted = REFERENCE.saved_hashes(
        tmp_path / 'ordinal-pin', excluded=True, order_reference=order_reference
    )
    actual = retained_hashes(ordinary, converted, previous)
    if actual != order_reference:
        legacy = tmp_path / 'ordinal-pin'
        original = tmp_path / 'input-banks'
        for name, digest in actual.items():
            if digest == order_reference.get(name) or not name.startswith((
                'experiments/',
                'structures/',
            )):
                continue
            authored = original / name
            if not authored.is_file():
                authored = source / name
            if authored.is_file() and (legacy / name).is_file():
                output = legacy / name
                output.write_bytes(
                    restore_frozen_spelling(output.read_bytes(), authored.read_bytes())
                )
        ordinary = REFERENCE.saved_hashes(legacy, order_reference=order_reference)
        converted = REFERENCE.saved_hashes(legacy, excluded=True, order_reference=order_reference)
        actual = retained_hashes(ordinary, converted, previous)
    if case in CARRIED_CASES:
        check_renewed(tmp_path / 'saved', case)
        record_property(
            'carried_computed_columns',
            json.dumps(check_computed(tmp_path / 'saved', __import__('edi')), sort_keys=True),
        )
        record_property(
            'carried_result_hashes',
            json.dumps(
                {
                    'case': case,
                    'before': previous,
                    'after': actual,
                },
                sort_keys=True,
            ),
        )
    assert actual == carried_hashes(previous, case), (
        ' I22 save must retain the pre-move bytes of every file in this project'
    )


def historical_corpus_absorption(data):
    anchor = b'_absorption.abscor1 0.0(10)\n'
    removed = b'_absorption.abscor2 0.0\n'
    assert data.count(anchor) == 1 and removed not in data, (
        'The removal of abscor2 retires only the zero-valued second absorption coefficient'
    )
    return data.replace(anchor, anchor + removed, 1)


def legacy_corpus_absorption_hashes(source, expected):
    """Recover the three old NCAF source files through the removal of abscor2 only."""
    hashes = {}
    for name in ('wish_2_9.edi', 'wish_4_7.edi', 'wish_5_6.edi'):
        relative = f'experiments/{name}'
        data = historical_corpus_absorption((source / relative).read_bytes())
        digest = hashlib.sha256(data).hexdigest()
        assert digest == expected[relative], (
            'Restoring the retired zero must recover every byte of the pinned NCAF source'
        )
        hashes[relative] = digest
    return hashes


def assert_relation_input_hashes(source, tmp_path, case, expected):
    source = grouped_bank_copy(
        source,
        tmp_path / 'relation-input-banks',
        experiment_blocks.packed_experiment(ROOT / fixed_source_path(case.removeprefix('repo:'))),
    )
    current = historical_input_hashes(source)
    excluded = historical_input_hashes(source, excluded=True)
    if case == 'corpus:ncaf-wish-3bank-s5/project':
        authorized = legacy_corpus_absorption_hashes(source, expected)
        current.update(authorized)
        excluded.update(authorized)
    assert retained_hashes(current, excluded, expected) == expected, (
        'The current model must match the explicitly labelled post-change regression pin'
    )


def assert_pbso4_replacement(source, tmp_path):
    first, second = tmp_path / 'first', tmp_path / 'second'
    once = REFERENCE.observe(source, first)
    assert REFERENCE.observe(first, second) == once, (
        'The replacement Npr5 PbSO4 model must reach a byte-exact save fixed point'
    )
    edi = __import__('edi')
    profile = edi.Project.load(first).experiments[0].peak_profile
    assert (
        profile.function == edi.PeakProfileTypeEnum.CWL_PSEUDO_VOIGT_BERAR_BALDINOZZI
        and profile.mixing_eta_0.value == 0.25
        and profile.mixing_eta_0.free
    ), 'The replacement Npr5 selector retains the authored free mixing value on its profile'


def reviewed_input_hashes(source, case):
    relative = case.removeprefix('repo:') + '/'
    hashes = {}
    for path in experiment_blocks.source_files(source):
        name = path.relative_to(source).as_posix()
        data = metadata_bytes.pre_catalogue_bytes(path)
        if name == 'README.md':
            data = schema_six_inputs.previous_bytes(relative + name, data)
        if case in estimate_bytes.CASES and name == estimate_bytes.EXPERIMENT:
            data = estimate_bytes.without_category(data)
        hashes[name] = hashlib.sha256(data).hexdigest()
    return hashes


@pytest.mark.parametrize('case', sorted(BASELINE['cases']))
def test_save_matches_the_labelled_pre_move_regression_pin(tmp_path, case, record_property):
    live_source = REFERENCE.inputs()[case]
    before = require_committed_source(case, live_source)
    assert_pre_move_regression_pin(live_source, tmp_path, case, record_property)
    assert_source_unchanged(case, live_source, before)


def assert_pre_move_regression_pin(live_source, tmp_path, case, record_property):
    source = restored_source(live_source, tmp_path)
    expected = BASELINE['cases'][case]
    public_rows = json.loads(
        (ROOT / 'tests/fixtures/e04_t12_public_release/saved-metadata.json').read_text()
    )
    if case in public_rows:
        public = public_rows[case]
        assert public['prior_input_sha256'] == expected['input_sha256'], (
            'the public adaptation must retain every historical input pin'
        )
        assert public['prior_saved_sha256'] == expected['saved_sha256'], (
            'the public adaptation must prove all original saved bytes first'
        )
        expected = public
    # Before: no estimate category. After: exact manual/arpls category, with
    # every prior non-category byte and the complete input/output inventory retained.
    if case in estimate_bytes.CASES:
        expected = estimate_bytes.adapted_pin(
            expected, historical_copy(source, tmp_path / 'manual-input')
        )
    if case in RELATIONS['cases']:
        extension = RELATIONS['cases'][case]
        assert RELATIONS['claim'].startswith('REGRESSION PIN:'), (
            'engine-generated byte identities must explicitly declare a regression claim'
        )
        assert extension['before'] == expected, (
            'the declared model extension must preserve its immutable historical witness'
        )
        allowed = (
            {'analysis/analysis.edi', 'structures/cosio.edi'}
            if 'cosio' in case
            else {'structures/ncaf.edi'}
        )
        assert set(extension['allowed_files']) == allowed, (
            'the declared model extension may change only its relation or follower files'
        )
        for channel in ('input_sha256', 'saved_sha256'):
            after = extension['after_' + channel]
            assert set(after) == set(expected[channel]), (
                'a model extension must preserve the entire historical byte inventory'
            )
            assert all(
                after[name] == expected[channel][name] for name in after if name not in allowed
            ), 'a model extension must preserve every byte outside the declared changed files'
        expected = {
            'input_sha256': extension['after_input_sha256'],
            'saved_sha256': extension['after_saved_sha256'],
        }
        assert_relation_input_hashes(source, tmp_path, case, expected['input_sha256'])
        assert_saved_projection(
            source, tmp_path, rounded_pins(expected['saved_sha256']), case, record_property
        )
        return
    if case == 'repo:docs/user/cli/pd-neut-cwl_pbso4_beba-asymmetry/project':
        assert_pbso4_replacement(source, tmp_path)
        return
    if case.startswith('repo:') and REFERENCE.hashes(source) != expected['input_sha256']:
        reviewed = json.loads(
            (ROOT / 'tests/fixtures/table_display/regression-inputs.json').read_text()
        )
        relative = case.removeprefix('repo:') + '/'
        expected_live = {
            name.removeprefix(relative): digest
            for name, digest in reviewed['files'].items()
            if name.startswith(relative)
        }
        assert expected_live, 'Every adapted input must have a committed reviewed byte witness'
        with zipfile.ZipFile(
            ROOT / 'tests/fixtures/table_display/regression-inputs.zip'
        ) as archive:
            for name, digest in expected_live.items():
                assert hashlib.sha256(archive.read(relative + name)).hexdigest() == digest, (
                    'Reviewed input bytes and the full inventory must retain the committed pin'
                )
        live_raw = reviewed_input_hashes(live_source, case)
        assert live_raw == expected_live, (
            'changed live example bytes must equal the complete reviewed pre-catalogue input, '
            'independently of the position of main'
        )
        source = REFERENCE.committed_input(
            ROOT / fixed_source_path(case.removeprefix('repo:')), tmp_path / 'pre-move'
        )
        if case in estimate_bytes.CASES:
            (source / estimate_bytes.EXPERIMENT).write_bytes(
                metadata_bytes.pre_catalogue_bytes(live_source / estimate_bytes.EXPERIMENT)
            )
        source = current_source(source, tmp_path / 'history')
    assert (
        retained_hashes(
            REFERENCE.legacy_input_hashes(source, case),
            REFERENCE.legacy_input_hashes(source, case, excluded=True),
            expected['input_sha256'],
        )
        == expected['input_sha256']
    ), ' I22 the storage move cannot alter inputs to hide a serialization regression'
    assert_saved_projection(
        source, tmp_path, rounded_pins(expected['saved_sha256']), case, record_property
    )
    if case in estimate_bytes.CASES:
        estimate_bytes.require_saved(
            historical_copy(tmp_path / 'saved', tmp_path / 'manual-output'),
            BASELINE['cases'][case]['saved_sha256'][estimate_bytes.EXPERIMENT],
            expected['saved_sha256'][estimate_bytes.EXPERIMENT],
            rounded_pins(expected['saved_sha256'])[estimate_bytes.STRUCTURE],
        )


@pytest.mark.parametrize('case', sorted(EXTENSION['cases']))
def test_new_lif_project_matches_labelled_post_feature_byte_pin(tmp_path, case):
    inputs = REFERENCE.inputs()
    before = require_current_input(case, inputs[case])
    original = case
    if case in NEW_FIXED_POINTS:
        # The original corpus and CLI LiF subjects have identical complete pins.
        # Replay that retained input while testing the extended CLI input separately.
        original = 'corpus:lif-xray-s1/project'
        assert (
            EXTENSION['cases'][case]['input_sha256']
            == EXTENSION['cases'][original]['input_sha256']
        ), 'the retained LiF replay must match every original CLI input byte'
    original_before = (
        before if original == case else require_committed_source(original, inputs[original])
    )
    source = restored_source(inputs[original], tmp_path)
    expected = EXTENSION['cases'][case]
    assert REFERENCE.hashes(source) == expected['input_sha256'], (
        ' post-feature regression pin retains all input bytes and measured files'
    )
    saved = rounded_pins(expected['saved_sha256'])
    assert observe_legacy_pin(source, tmp_path / 'saved', order_reference=saved) == saved, (
        ' post-feature serialization regression pin retains the full saved inventory and bytes'
    )
    assert_source_unchanged(case, inputs[case], before)
    if original != case:
        assert_source_unchanged(original, inputs[original], original_before)


@pytest.mark.parametrize('damage', ['value', 'row-order', 'missing', 'extra', 'data'])
def test_byte_witness_observes_value_order_inventory_and_measured_files(tmp_path, damage):
    project = tmp_path / 'project'
    project.mkdir()
    model = project / 'project.edi'
    model.write_bytes(b'data_sample\nloop_\n_atom_site.id\n_atom_site.fract_x\na 0.125\nb 0.375\n')
    data = project / 'measured.dat'
    data.write_bytes(b'12.5 31.25 0.75\n13.75 44.5 1.25\n')
    expected = REFERENCE.hashes(project)
    assert set(expected) == {'project.edi', 'measured.dat'}, (
        ' I22 data files belong to the byte witness, not just model metadata'
    )
    if damage == 'value':
        model.write_bytes(model.read_bytes().replace(b'0.125', b'0.126'))
    elif damage == 'row-order':
        model.write_bytes(model.read_bytes().replace(b'a 0.125\nb 0.375', b'b 0.375\na 0.125'))
    elif damage == 'missing':
        model.unlink()
    elif damage == 'extra':
        (project / 'unexpected.edi').write_bytes(b'data_unexpected\n')
    else:
        data.write_bytes(data.read_bytes().replace(b'31.25', b'31.26'))
    assert REFERENCE.hashes(project) != expected, (
        ' I22 a changed value, row order, file inventory or measured byte must be visible'
    )


def reviewed_project_hashes(case, expected):
    edits = REVIEWED_PROJECT_EDITS.get(case, {}).get('files', {})
    assert all(expected.get(name) == edit['before'] for name, edit in edits.items()), (
        'Each reviewed project edit retains the independently recorded prior file hash'
    )
    return expected | {name: edit['after'] for name, edit in edits.items()}


def raw_source_hashes(case, source):
    hashes = example_starts.project_hashes(source)
    if case == f'repo:{latp_scan.CASE.as_posix()}/project':
        hashes.update(
            (f'../scan/{member.name}', latp_scan.digest(member.read_bytes()))
            for member in latp_scan.members()
        )
        template = ROOT / fixed_source_path(latp_scan.TEMPLATE)
        hashes['../data/bm01.xye'] = latp_scan.digest(template.read_bytes())
    return hashes


def require_committed_source(case, source):
    hashes = raw_source_hashes(case, source)
    fingerprint = hashlib.sha256(
        json.dumps(hashes, sort_keys=True, separators=(',', ':')).encode()
    ).hexdigest()
    assert fingerprint == COMMITTED_SOURCE_PINS[case], (
        f'The current fixed-point witness rejects changed live example bytes for {case}. '
        f'Expected committed source {COMMITTED_SOURCE_PINS[case]}, got {fingerprint}'
    )
    return hashes


def assert_committed_source_inventory(inputs):
    assert set(COMMITTED_SOURCE_PINS) == set(inputs), (
        'Each project must have an independently recorded raw source fingerprint'
    )
    for case, source in inputs.items():
        require_committed_source(case, source)


def assert_source_unchanged(case, source, before):
    after = raw_source_hashes(case, source)
    changed = sorted(
        name for name in before.keys() | after.keys() if before.get(name) != after.get(name)
    )
    assert not changed, f'Saving must preserve every raw source byte for {case}: {changed}'


def require_retake_input(case, source, retake):
    expected = retake['after']
    if case in INPUT_TRANSITIONS['cases']:
        transition = INPUT_TRANSITIONS['cases'][case]
        assert transition['before']['input_sha256'] == expected, (
            'The current input transition retains the complete committed retake witness'
        )
        expected = transition['after']['input_sha256']
    assert expected == reviewed_project_hashes(case, retake['after']), (
        'The reviewed edits and the input transition describe the same retake bytes'
    )
    assert example_starts.project_hashes(source, historical=True) == expected, (
        'The current fixed-point witness retains the complete historical retake input bytes'
    )


def require_current_input(case, source):
    source_before = require_committed_source(case, source)
    if case not in NEW_FIXED_POINTS:
        return source_before
    retake = example_starts.receipt()['projects'].get(case)
    if retake is not None:
        require_retake_input(case, source, retake)
        return source_before
    expected = NEW_FIXED_POINTS[case]['input_sha256']
    if case in INPUT_TRANSITIONS['cases']:
        row = INPUT_TRANSITIONS['cases'][case]
        assert INPUT_TRANSITIONS['claim'].startswith('REGRESSION PIN:'), (
            'Recorded project input hashes are labelled regression pins, never correctness oracles'
        )
        prior = ADMITTED_CASES.get(case, BASELINE['post_feature_fixed_points'].get(case))
        assert row['before'] == prior, (
            'A current-input adaptation retains the complete historical byte witness unchanged'
        )
        if case in REVIEWED_PROJECT_EDITS:
            assert reviewed_project_hashes(case, prior['input_sha256']) == expected, (
                'The per-file reviewed edits reproduce the complete fixed-point transition'
            )
    else:
        expected = reviewed_project_hashes(case, expected)
    if case in REVIEWED_INPUT_EDITS:
        row = REVIEWED_INPUT_EDITS[case]
        assert row['before'] == expected[row['file']], (
            'Each reviewed input edit binds its exact prior recorded file bytes'
        )
        expected = {**expected, row['file']: row['after']}
        if live_files := row.get('live_files'):
            live_pins = {row['file']: row['after']} | {
                name: entry['sha256'] for name, entry in live_files.items()
            }
            assert source_before == live_pins, (
                'Reviewed inputs match the exact live file inventory and contents'
            )
    admitted = ADMITTED_CASES.get(case, {})
    if admitted.get('physical_files'):
        actual = example_starts.project_hashes(source, historical=True)
        if historical := admitted.get('historical_bank_sha256'):
            assert REFERENCE.hashes(source, historical_banks=True) == historical, (
                'The packed WISH inputs retain the exact historical bank and structure bytes'
            )
    else:
        actual = REFERENCE.hashes(source, historical_banks=True)
    edit_file = {
        'corpus:si-sepd-ikeda-carpenter/project': 'experiments/sepd.edi',
        'repo:docs/user/cli/pd-neut-tof_si-sepd_ikeda-carpenter/project': 'project.edi',
    }.get(case)
    if edit_file is not None:
        assert source_before[edit_file] == NEW_FIXED_POINTS[case]['input_sha256'][edit_file], (
            'The Ikeda-Carpenter cases retain the exact authored input before projection'
        )
    if case == f'repo:{latp_scan.CASE.as_posix()}/project':
        assert not (source / latp_scan.SCAN_DIR).exists(), (
            'The linked LATP source keeps its scan members outside the project'
        )
        actual.update(
            ((latp_scan.SCAN_DIR / member.name).as_posix(), latp_scan.digest(member.read_bytes()))
            for member in latp_scan.members()
        )
    assert actual == expected, (
        'the current fixed-point witness retains the complete independently recorded input bytes'
    )
    return source_before


@pytest.mark.parametrize('damage', ['value', 'row-order', 'missing', 'extra', 'data'])
def test_extended_lif_input_cannot_escape_its_complete_byte_witness(tmp_path, monkeypatch, damage):
    case = 'repo:docs/user/cli/pd-xray-cwl_lif_single/project'
    inputs = REFERENCE.inputs()
    require_current_input(case, inputs[case])
    changed = tmp_path / 'changed'
    shutil.copytree(inputs[case], changed)
    experiment = changed / 'experiments/cu_ka.edi'
    text = experiment.read_text()
    if damage == 'value':
        experiment.write_text(
            text.replace(
                '_instrument.setup_wavelength_2 1.5444', '_instrument.setup_wavelength_2 1.5451', 1
            )
        )
    elif damage == 'row-order':
        experiment.write_text(text.replace('10 1 0 1\n10.025 2 0 1', '10.025 2 0 1\n10 1 0 1', 1))
    elif damage == 'missing':
        experiment.unlink()
    elif damage == 'extra':
        (changed / 'unexpected.dat').write_text('12.5 31.25 0.75\n')
    else:
        experiment.write_text(text.replace('10.025 2 0 1', '10.025 2 0.375 1', 1))
    assert REFERENCE.hashes(changed) != REFERENCE.hashes(inputs[case]), (
        'each current-input escape must change real scientific or inventory bytes'
    )
    monkeypatch.setattr(REFERENCE, 'inputs', lambda: {**inputs, case: changed})
    with pytest.raises(AssertionError, match='current fixed-point witness'):
        test_new_lif_project_matches_labelled_post_feature_byte_pin(tmp_path / 'replay', case)
    with pytest.raises(AssertionError, match='current fixed-point witness'):
        test_c13_t6_new_projects_have_a_second_save_fixed_point(tmp_path / 'fixed-point', case)


@pytest.mark.parametrize(
    'case',
    POLYNOMIAL_CASES + RELATION_CASES + ADP_AND_SCAN_CASES + sorted(NEW_FIXED_POINTS) + FCJ_CASES,
)
def test_c13_t6_new_projects_have_a_second_save_fixed_point(tmp_path, case):
    inputs = REFERENCE.inputs()
    assert case in inputs, ' every new declared project needs its serialization witness'
    source = inputs[case]
    before = require_current_input(case, source)
    first = tmp_path / 'first'
    second = tmp_path / 'second'
    once = REFERENCE.observe(source, first, retain_files=True)
    assert_source_unchanged(case, source, before)
    first_before = example_starts.project_hashes(first)
    twice = REFERENCE.observe(first, second, retain_files=True)
    assert_source_unchanged(case, source, before)
    assert example_starts.project_hashes(first) == first_before, (
        'The second save must preserve every raw byte of its first-save source'
    )
    assert once == twice, (
        ' canonical serialization must reach a byte-exact fixed point on the second save'
    )


def test_c34_t28_live_main_provenance_cannot_hide_changed_scientific_input(
    tmp_path, monkeypatch, record_property
):
    case = 'repo:docs/user/cli/pd-neut-cwl_cosio-d20_start-4/project'
    source = REFERENCE.inputs()[case]
    # The main boundary must reach the live tree before any historical metadata projection.
    test_save_matches_the_labelled_pre_move_regression_pin(
        tmp_path / 'ordinary', case, record_property
    )
    changed = tmp_path / 'changed-input'
    shutil.copytree(source, changed)
    structure = changed / 'structures/cosio.edi'
    text = structure.read_text()
    line = next(line for line in text.splitlines() if line.startswith('_cell.length_a'))
    structure.write_text(text.replace(line, '_cell.length_a 12.375', 1))
    assert structure.read_text() != text, (
        'I22 the provenance escape must really alter a scientific input before saving'
    )
    monkeypatch.setattr(REFERENCE, 'inputs', lambda: {case: changed})
    with pytest.raises(AssertionError, match='changed live example bytes'):
        test_save_matches_the_labelled_pre_move_regression_pin(
            tmp_path / 'damaged', case, record_property
        )


@pytest.mark.parametrize('damage', ['mode', 'method', 'missing', 'duplicate', 'extra', 'value'])
def test_manual_estimate_byte_extension_refuses_rebanked_unrelated_changes(damage):
    before = b'data_hrpt\n\n_background.intensity 37.125\n'
    after = before + estimate_bytes.BLOCK
    old_hash = hashlib.sha256(before).hexdigest()
    estimate_bytes.require_bytes(after, old_hash, hashlib.sha256(after).hexdigest())
    if damage == 'mode':
        after = after.replace(b'manual', b'auto')
    elif damage == 'method':
        after = after.replace(b'arpls', b'snip')
    elif damage == 'missing':
        after = after.replace(b'_background_estimate.method arpls\n', b'')
    elif damage == 'duplicate':
        after += estimate_bytes.BLOCK
    elif damage == 'extra':
        after += b'_background_estimate.width 3.125\n'
    else:
        after = after.replace(b'37.125', b'37.126')
    with pytest.raises(AssertionError, match='manual estimate'):
        estimate_bytes.require_bytes(after, old_hash, hashlib.sha256(after).hexdigest())
