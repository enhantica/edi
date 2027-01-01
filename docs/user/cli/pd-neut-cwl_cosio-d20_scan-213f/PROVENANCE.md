# pd-neut-cwl_cosio-d20_scan-213f: provenance

## Sources

- **Data:** the 213 D20 (ILL) patterns of Co₂SiO₄ in `cosio-d20-scan-213f.zip` of `easyscience/diffraction`
  (`data/measured/`, zip sha256 `1bd6e37d693fd47a5ff7e95e86aeb94eb8f645c8fd44fed31ab8d7255b377e23`), licence
  BSD-3-Clause, measured while cooling from 497.379 K to 2.344 K. The first 162, `01_001` to `01_162` (497.379 K to
  50.414 K), are copied byte-identical from [`pd-neut-cwl_cosio-d20_scan-162f`](../pd-neut-cwl_cosio-d20_scan-162f/PROVENANCE.md),
  which stays unchanged. The other 51, from 49.510 K to 2.344 K, are the zip's members renamed to continue the cooling
  index, `01_163_049p5100.dat` to `01_213_002p3440.dat`, so name order is cooling order. Every file is a member of the
  zip, byte for byte; the table below names each file's zip member and its SHA-256.
- **Model:** the structure and experiment of [`pd-neut-cwl_cosio-d20_2k`](../pd-neut-cwl_cosio-d20_2k/PROVENANCE.md),
  with every atom's Biso free here (the owner, 2026-11-03), Co1 and Co2 sharing one value through the analysis's
  constraint: the nuclear and magnetic structure (Pnma.1, k = 0; Co1's moment starts at (0, 2.5, 0) μB with its a
  and b components free and its c component held at 0, Co2's at (0, 2, 0) μB with its b
  component free), the Thompson-Cox-Hastings
  pseudo-Voigt profile with Finger-Cox-Jephcoat asymmetry, a background of 21 free points, and the excluded regions
  0–6°, 150–180° and 64.5–64.8°, the last around the dead D20 detector cell at 64.6953°. The asymmetry's S/L
  and D/L are both held at 0.0619, the shared value the 2.3 K example fitted when this project was made (it now
  fits 0.0627(9), within its s.u.): they describe the instrument, not the sample, so they stay the same at every
  temperature. The Lorentzian width Y is held at 0.0114, the value the 2.3 K example fits with Y free (0.0114(48)):
  freed in every file, Y trades against U, V and W, and the fits then depend on the order the files are fitted in
  (summed reduced χ² 1146.44 one after another, up to 1152.7 with two to five files at once). Held, both give 1146.28
  and 1146.29 and agree within 0.0032 per file (the owner, 2026-11-04). The Co²⁺ form factor is the 2.3 K example's,
  ⟨j0⟩ + C₂⟨j2⟩, with C₂ held at 0.589, the value that example fits (C₂ = 2/g − 1 against J, g ≈ 1.26): freed in
  each file it agrees with that value below about 51 K and is not determined above, where the moments are near zero.
- **Analysis:** the 162-file scan's sequential settings (data directory, file pattern, temperature from each file's
  `TEMP` line, Co1 and Co2 sharing one displacement parameter), the fast descent, and
  `_sequential_fit.reverse true`: the fit runs from 2.344 K upwards, each file starting from the previous result, so
  the first file is the 2.3 K pattern fitted with the displacement parameters free as well. With the default descent
  a scan started the other way, from 497 K, stopped its first file in a shallower minimum of the profile widths and
  kept it at every temperature (summed reduced χ² 1151.6 against 1146.4); with the fast descent both directions
  reach the same result, for about 30 % more time. These three moment components stay free at every temperature;
  above the Néel temperature, about 50 K,
  most fit to exactly zero, with an s.u. that bounds their size.

## Expected values

`expected.json` pins the number of free parameters, 45, counted from the model (an independent reference), and the
terminal record of this project's own fit as **regression pins**, which gate drift, not correctness: the last file,
`01_001` (497.379 K), reduced χ² 4.322075055 after 6 iterations, measured by `python -m edi fit --report machine`
with this project's analysis, linked against crysta `2948ccef`, `OMP_NUM_THREADS=1` (re-pinned 2026-11-04 when Y was
held, from 4.32385689, and again for the dipole form factor, from 7 iterations). The moments falling towards
zero as the temperature approaches 50 K (A. Sazonov et al., Acta Cryst. B65 (2009) 664–675) is a sanity check, not a
reference.

## Data files

| file | zip member | SHA-256 |
| --- | --- | --- |
| `01_001_497p3790.dat` | `497p3790_all594842.dat` | `22db61d0c3782c2614c6fccb92e1b9861010bfdb391ff87fa7ab0f53abcfc37f` |
| `01_002_497p3410.dat` | `497p3410_all594841.dat` | `ef3eaf0029ac15202d49952f66caf1d30a8d4ca3adf82e76f3a89ef4a843728d` |
| `01_003_497p2280.dat` | `497p2280_all594840.dat` | `12df6cee20e6241e84a392053ef1ad6cb9cc153d96ddbd95b025ba79f4c22734` |
| `01_004_497p0360.dat` | `497p0360_all594839.dat` | `943ff86fb9bf5d264f4a2d41e64b1d5711f26ab76de4cb90c0545900e92c674e` |
| `01_005_496p5900.dat` | `496p5900_all594838.dat` | `5f3023b3820eb243fe8186c8f9ff953e1325c0d767097174f77e94419f1d8094` |
| `01_006_495p3740.dat` | `495p3740_all594837.dat` | `f2025c68fdd8fc3de28b057382d9087ea6c0b92dbec0c1b9eca54dc0ef41f2d4` |
| `01_007_489p9560.dat` | `489p9560_all594836.dat` | `2898a2b6434c15f02eff1c1994fa8c896c6d92b93d15a15994854e75be060aef` |
| `01_008_485p7350.dat` | `485p7350_all594835.dat` | `de3f00765f6765b80157d75947c7517e997dfea579adcc76251fe644a9a7ba70` |
| `01_009_481p2260.dat` | `481p2260_all594834.dat` | `021d76aad5f57879aefa516eefc96418536d0f42af793e6a0d47d6f407e05005` |
| `01_010_476p9800.dat` | `476p9800_all594833.dat` | `1dc012ecb202cb10c04d5a70be15c2a9734c2b37d547f564ecee9d2c9abedefa` |
| `01_011_472p5840.dat` | `472p5840_all594832.dat` | `acd16e373fdfe9e3cc5c597be55ec304109578badf82df8743d69f07a58ca9c0` |
| `01_012_468p2800.dat` | `468p2800_all594831.dat` | `f78b5d3d9da83a3f003535847f2610e52e7dfd8374ee5950a0c3c34109f56462` |
| `01_013_463p8850.dat` | `463p8850_all594830.dat` | `d5c22e9a92bfaf425cd6ab3633325319d7a62db6e65d3916e97447c6422fd30c` |
| `01_014_459p2510.dat` | `459p2510_all594829.dat` | `dd07ea491ebb2a9fd37a9b0a6204e82367ea4a1954315778ceb2fe585d93bbd4` |
| `01_015_454p8870.dat` | `454p8870_all594828.dat` | `48231f25702a2c8e550c09f6272b5305549297e7647b59b7a3d8d6b28810b1a4` |
| `01_016_450p3320.dat` | `450p3320_all594827.dat` | `6e363f78be7d54a57830bca46b5bd0a18f768f6b15dd8a68ed6c1d292216fb03` |
| `01_017_446p0030.dat` | `446p0030_all594826.dat` | `89c898df19634d5672e76798c37bc9e8551bb5678767e988bc41d735173483e0` |
| `01_018_441p4020.dat` | `441p4020_all594825.dat` | `aca3572c999b8cf60592ea7b884f67ecc8a90664361f4e6aa15590b6ef8ea6e0` |
| `01_019_437p1320.dat` | `437p1320_all594824.dat` | `f6418e949ff522365390f777c197ab7fbd9d76cded8c04d7d4a509a51e8b877b` |
| `01_020_433p0150.dat` | `433p0150_all594823.dat` | `a3d5a690e7a7b31263035b240181507e751f6b7f0ba35b77c29cd82d6bb535fd` |
| `01_021_428p4870.dat` | `428p4870_all594822.dat` | `b80cc00f57695d56589aa857d1c72fd921acc2ec2c45adecc4d2901e49e3bff4` |
| `01_022_424p1020.dat` | `424p1020_all594821.dat` | `458d5d83a455d35efe65f3a9a518cf0b66d677b280be587868a6cb9e7af2db38` |
| `01_023_419p4530.dat` | `419p4530_all594820.dat` | `33611d2a5959694b1dbe9d228db99613afe5431bc35a43e61764267a73be83d4` |
| `01_024_415p1880.dat` | `415p1880_all594819.dat` | `7a9fdd55cf98f32e0ec00e042999c4555b5c818c9429d6daf41fc7a166bac478` |
| `01_025_410p7830.dat` | `410p7830_all594818.dat` | `d0e151a4805a8c29be88b33249f11e1f5414e9de25dffde20869b202cdeb72ec` |
| `01_026_406p1830.dat` | `406p1830_all594817.dat` | `7fa18447b1981382d68d30c896b87af509f6bba264bc1013af1650cb5b34383e` |
| `01_027_402p1390.dat` | `402p1390_all594816.dat` | `a68b8fae71666b66d6139375978379ab63ce7facb1f4c63a343262c47e81270b` |
| `01_028_397p5640.dat` | `397p5640_all594815.dat` | `450d09ba353d52cf88805f153913f308ec51428aa279649911a5297dd4106f25` |
| `01_029_393p2660.dat` | `393p2660_all594814.dat` | `6ebb10a745535d973fbaa3aa16bcf57f163ad99d67cedb123f6739cc0d19989a` |
| `01_030_388p8760.dat` | `388p8760_all594813.dat` | `2fe4da899cfec93b4685f5ddf48cb98f639901dc2239bced310739522ed301ba` |
| `01_031_384p6000.dat` | `384p6000_all594812.dat` | `c051142ae04c23efe2323ca6ffbbdf39ee6571371d26dcc00c1cf592ff97ee55` |
| `01_032_380p2820.dat` | `380p2820_all594811.dat` | `e03e997f68637b4df7b60513c7845a260b01726f3f67fa804b355a71b94de8f5` |
| `01_033_375p8110.dat` | `375p8110_all594810.dat` | `a56ff8f5849e1e3fe67b6858352fcc88c24a53cfe579df98e97d48c2e2d9f055` |
| `01_034_371p4350.dat` | `371p4350_all594809.dat` | `76e2fd2646d8c37d1d357e4479b20e29a47c41ee357614f7d947a8c1fcbb7ce3` |
| `01_035_362p8190.dat` | `362p8190_all594807.dat` | `424bea57f499991eb8aa7d224373a6bd73d0107c0977c06f0db15ed1eaab8ccc` |
| `01_036_358p4140.dat` | `358p4140_all594806.dat` | `1006fc6e31bbd16528ac73eccd0e115148bcdfb75b397df5a11a5849d96131bc` |
| `01_037_354p1160.dat` | `354p1160_all594805.dat` | `0e6a05e598dadc199dd04823bed2db908f96e104cbb5359fc824893a657adc1f` |
| `01_038_349p8060.dat` | `349p8060_all594804.dat` | `206f085b19fa066d2b473479221c460287a40f19f5e7c1f0320c2979c8ffe32a` |
| `01_039_345p2570.dat` | `345p2570_all594803.dat` | `5f1b51a111b63db9d3154dd6fa9e2dfc1c18cdaccfcd38a0f6cc97dae5e79615` |
| `01_040_340p7230.dat` | `340p7230_all594802.dat` | `7855c5f97795bcb99310acd974b65fc6aad8a5d157f41aec9bdf2802533414ac` |
| `01_041_336p6280.dat` | `336p6280_all594801.dat` | `10d3cb20af02ac533a17e0966dd41f3fb80f80bfdc5e2763d4e92b08485640f0` |
| `01_042_332p2660.dat` | `332p2660_all594800.dat` | `03fe53d66954d3935bbbca3c39dda6ec625c1f5627c6eb6d89e94d0364ade80e` |
| `01_043_327p9190.dat` | `327p9190_all594799.dat` | `f8dbe59316ee34514cf8ddd5502b5b53609276ce3117e05d87ac7ac9afd97aec` |
| `01_044_323p3350.dat` | `323p3350_all594798.dat` | `c038f2e38226ad3fd2281b55fbb39cf04a6ef2dc3d4f0276b5c8bf0ba393024f` |
| `01_045_319p0710.dat` | `319p0710_all594797.dat` | `5c2058a222ef253a0f46235b9615cf957e6414b4e52f4138dfb64be5fd173af4` |
| `01_046_314p8200.dat` | `314p8200_all594796.dat` | `08d4bf74090bd142686ba02fe36c6642f4117480d0f9026b3e3a307ca64b6ed8` |
| `01_047_310p9350.dat` | `310p9350_all594795.dat` | `fec1490aaf6f59a7464c3b21cdedf6333cb3d764f8d9a13ac62478cb2d981afa` |
| `01_048_306p6800.dat` | `306p6800_all594794.dat` | `29e6848c38f889e1bc839bac949c3b2404abe2f9a652a604fc4542fe55d52dc3` |
| `01_049_303p0940.dat` | `303p0940_all594793.dat` | `70240b3346e701baaa43629897aeb121f54cd19aff707eabe45d2524844ca664` |
| `01_050_300p4240.dat` | `300p4240_all594792.dat` | `92e8342610fa5d0f5a749a9b4dc29479c3ac75b052db2c9a2393155bf354b28c` |
| `01_051_299p3940.dat` | `299p3940_all594791.dat` | `dd2bf75b4d8e3ae22bf9643d3be77773d3b5317b6ab8a273b802bb3640059874` |
| `01_052_299p2050.dat` | `299p2050_all594790.dat` | `4565452f1baca8f389bcf7d8e47faef032fc945105c95923f74ddd4b6709c410` |
| `01_053_298p8330.dat` | `298p8330_all594789.dat` | `841b483ddd09b3c2e767db9bb9890c5ac2d1d3a937b51da72f3bc18871e3e79b` |
| `01_054_298p0250.dat` | `298p0250_all594788.dat` | `eb716b2eecde0c12d3329a5651ab8d3945e07d0929a802c164b15868861dd689` |
| `01_055_296p4040.dat` | `296p4040_all594787.dat` | `acf75bbc5a6a1e60f2fec3d8e7d6101374ee8528af85817d84a816c2681eca6a` |
| `01_056_290p7210.dat` | `290p7210_all594786.dat` | `940bcd89b8fe5ac1ac574ac558dcc921e82ea8b40238c76209b0bc786ad22eee` |
| `01_057_286p2140.dat` | `286p2140_all594785.dat` | `90525f159ad2e7b5dba17ba5e5a817b03e81b9bb850373e34de26fc30e00bd8d` |
| `01_058_281p9010.dat` | `281p9010_all594784.dat` | `243f7d2144ece905f6de4f72acbff36fad21f42706937370f63b21afdd3ba325` |
| `01_059_277p4860.dat` | `277p4860_all594783.dat` | `7283650bc9654d294ddb40e2e97f293f9be346e04dc3b01ab80def0c379ddba1` |
| `01_060_273p0910.dat` | `273p0910_all594782.dat` | `6e6045caf495e42b716d4a14b0544ae4465e7f61b9db4200b8740f2137c33043` |
| `01_061_268p6170.dat` | `268p6170_all594781.dat` | `56ae5f39aff745c323b4143c019c828b649dd24cb38b6dd995710f747cdea63b` |
| `01_062_264p2270.dat` | `264p2270_all594780.dat` | `cac5e46d43612d7f3e44829e0b83606258443922c94ab58cf5f5da9767e1eef3` |
| `01_063_259p8830.dat` | `259p8830_all594779.dat` | `7d831ef5c563487fead89e89d0b2f663265a34c8d8d1ca8615f7147fa88926d9` |
| `01_064_255p4710.dat` | `255p4710_all594778.dat` | `9b7bee4d7bce1b21a6c949784dcc77cbe1c4f68dac20b6e1f5403d7e416892ff` |
| `01_065_250p8860.dat` | `250p8860_all594777.dat` | `5f1d25db589640730d6dfb7c267af35b6c0d108e30e927467c780335b65b711c` |
| `01_066_246p4910.dat` | `246p4910_all594776.dat` | `1475795b475c580b6bebef7a47b544c125adb53e056c5e0234cc04943212fdda` |
| `01_067_242p0240.dat` | `242p0240_all594775.dat` | `a809c348dc88901c28d6a2bba6675fdcd92759739b52287aef810827d9350872` |
| `01_068_237p6280.dat` | `237p6280_all594774.dat` | `17bc9c32998fc52f5a707528e0bb34a5f5a3c758460c06a680106d7f8b15d509` |
| `01_069_233p1580.dat` | `233p1580_all594773.dat` | `353eb5a64530acc7d801ff266b4c26a28edf1f0d106cb53f31b1dabb0784cac1` |
| `01_070_228p8500.dat` | `228p8500_all594772.dat` | `fa65084b98954849ab8c758c025c9d54844eccf44191b4a17f0af0048cc2aafb` |
| `01_071_224p4280.dat` | `224p4280_all594771.dat` | `1d3a611527ac7c9e20d2630f570ba3d2501d06c203f30b135d59d71dc6c24607` |
| `01_072_220p0320.dat` | `220p0320_all594770.dat` | `b96c8d59b7f83d69264b2f0b9d788f510424ba4b05ab05877b3f378ea28971ea` |
| `01_073_215p5290.dat` | `215p5290_all594769.dat` | `2bb93ecf6d608b203a456fc6105f09a4da91fabdb918040bdca1f376e4eb20e1` |
| `01_074_211p2050.dat` | `211p2050_all594768.dat` | `de09bfbe03355eb1707e5a3f9782e5e8264b6306003ea3c43340853cd98378e1` |
| `01_075_206p8010.dat` | `206p8010_all594767.dat` | `b25f8a037ebda34163d413ad3f86663a10c2de1e16479dbcd0213318421cdb6b` |
| `01_076_202p4320.dat` | `202p4320_all594766.dat` | `850dc3873eb6e1351365d111421a6dd56965d3f13096f8a99761fdaf45939b6f` |
| `01_077_198p0270.dat` | `198p0270_all594765.dat` | `821331225f83ffebfd52964851dc3d87b99f2767afc0229014d755b2ad93961a` |
| `01_078_193p7040.dat` | `193p7040_all594764.dat` | `0f3bd513597e7753ac9be045536f431e00616e13b7d4d7a69d94bf9bb5660ed6` |
| `01_079_189p3940.dat` | `189p3940_all594763.dat` | `9fd207d48eb77ecf979aaaa1cfcb1efe09edfa7259a5b26150a9669a70b5ec86` |
| `01_080_184p9760.dat` | `184p9760_all594762.dat` | `be54656813c1d4be8e78e622770e4bbc63e2f78e8600097dbae0337a2ace7f15` |
| `01_081_180p6510.dat` | `180p6510_all594761.dat` | `a35ba186cfd2383fc5610becdcd625108a38e3606c48aab96cff1f1a6d49d0cb` |
| `01_082_176p5080.dat` | `176p5080_all594760.dat` | `99e844a0e5fcf2cabb3afcb4e54e7b6685d3678191371241417600b878b78e9d` |
| `01_083_172p2020.dat` | `172p2020_all594759.dat` | `adab65cb6294027bb3ae955a72eb27eec38f463125f8747d5ca95c22f6f7d7b2` |
| `01_084_167p8070.dat` | `167p8070_all594758.dat` | `cccb96e06d3430b50321be31f750bce1d93c9577e8baf8fe6b5571e838e9d483` |
| `01_085_163p5550.dat` | `163p5550_all594757.dat` | `b49dda0e6f80077784a6e3075d6f3e5c277b2ea61c381fb54eeca92abcf088c3` |
| `01_086_159p2290.dat` | `159p2290_all594756.dat` | `e0412cd8d7fc27c4a70276f921cf3bd2fc42216399bc37347529045cbabd3bf2` |
| `01_087_154p8790.dat` | `154p8790_all594755.dat` | `786ec6d894d6c72e98bcd75a6f6d33f79e67380ecd6f1306518cd702ced85776` |
| `01_088_150p5940.dat` | `150p5940_all594754.dat` | `9bef7dde185a0e05295b7b2cfc571759148a38b5a9e7d20c2ebb7155ce77b9f6` |
| `01_089_146p2570.dat` | `146p2570_all594753.dat` | `187774183b67a14b26fd9ca37fd2c83e1499c685aeacca49d269875e4f27fe21` |
| `01_090_142p0530.dat` | `142p0530_all594752.dat` | `2f52bfef144edebe852b12e23351f05f97e50a573181c1f2c14383444bd16987` |
| `01_091_137p9060.dat` | `137p9060_all594751.dat` | `9cbb27d5e6862e44010e27b37e2e6bc092eff833555d83a6bb40c2ff4ddc7b2c` |
| `01_092_133p7450.dat` | `133p7450_all594750.dat` | `ed8e8a37b1b57b1ec606e2c5ee57d40d946d34249e879ab44fd5505c79f1da45` |
| `01_093_129p5840.dat` | `129p5840_all594749.dat` | `48b543ba633903102e0be89434ef4269cfec2faabddcc4209471a1228d63491e` |
| `01_094_125p4340.dat` | `125p4340_all594748.dat` | `a5fc59c5920f766e8057cde53301488b64fb737f2fe69ea2db029d8a1d6c6124` |
| `01_095_121p3580.dat` | `121p3580_all594747.dat` | `31e9e79b02c15a215dfb9d25f79e69a9989b8f69413608a04954c3392733de27` |
| `01_096_117p1490.dat` | `117p1490_all594746.dat` | `1e9cd3e8c1ec347cb153e9cef1754912b90d64919206cba528ec107579b7f71b` |
| `01_097_113p0630.dat` | `113p0630_all594745.dat` | `04e9db3d4b807c246171fa9efc761987edd89b8e4c0bbbc4db58149e2e21d61f` |
| `01_098_109p2600.dat` | `109p2600_all594744.dat` | `fe318a1be180fe8bb36553072a06fcb914716f775e4178c57196c3f54bbe7440` |
| `01_099_105p6360.dat` | `105p6360_all594743.dat` | `a1db92e7f37ab2530b18f9c979e7626e81d320fdc62e0a99ad6b55257912ea08` |
| `01_100_103p0030.dat` | `103p0030_all594742.dat` | `2c963c020313193b28e64a42e7d217b52e3548dbd22e17a6bb1ce212b19ecc99` |
| `01_101_101p9130.dat` | `101p9130_all594741.dat` | `b60e169864b4fcc0a34c5cd18bdcda39eb73565319b70d1dcea644602e266bcf` |
| `01_102_101p8800.dat` | `101p8800_all594740.dat` | `fce7aae98c761517eab36c3435fad63f1b54b42cfeed5d9aa3dd6cc52507cade` |
| `01_103_101p8220.dat` | `101p8220_all594739.dat` | `380ec121a9e49a470b3cb567c66739ccba346c9959ea8ac3e7f5d5866d7aec8c` |
| `01_104_101p6830.dat` | `101p6830_all594738.dat` | `660fd2627db86042128122ba1979627462e9787bed8746fb3683891a726bf9b4` |
| `01_105_101p3630.dat` | `101p3630_all594737.dat` | `122de03f7e29f0ba58bfa1e62a16d21f1d70ac179f7150af95825078a1b377d4` |
| `01_106_100p5400.dat` | `100p5400_all594736.dat` | `2cdd6346481323006d05564bdd8c58cc7522e6440ef5333d785abf2def2f9efa` |
| `01_107_099p5650.dat` | `099p5650_all594735.dat` | `28eaf543a7cc252ac4e9f82c0c449071c9892e3306483c929232a28efe10f4f0` |
| `01_108_098p5500.dat` | `098p5500_all594734.dat` | `6a23ea8bcc2c3014e7d5fb60d525105a6c1ba1d4908f6042535ee90192b77219` |
| `01_109_097p5340.dat` | `097p5340_all594733.dat` | `f1fb0335a3df055a0dd1d468f23c430aef3d41c33555c684d8e4ced5ed4ba78e` |
| `01_110_096p4920.dat` | `096p4920_all594732.dat` | `bb9babfd6b49b4cb019f007ac4f9683a14c8dc9f89fc9eddd092677094bf41de` |
| `01_111_095p5170.dat` | `095p5170_all594731.dat` | `23e84372a799fba239ccc6e3c7beac018b9c17c73c3ebf43ccf1d332cddb677b` |
| `01_112_094p4880.dat` | `094p4880_all594730.dat` | `fbb59687dfec327ef1368e073bdf04a3b61fc071a78f89803751235ea32ab9fb` |
| `01_113_093p4840.dat` | `093p4840_all594729.dat` | `91e30e877319e41a9a13e9ea2171d71f9de992c31e9ec6bd063f92e7c9c3e228` |
| `01_114_092p4800.dat` | `092p4800_all594728.dat` | `341c1a1e0b27ed7b8182971ab13b4cf68657d5b9f40e78e9f68efea059fb3e67` |
| `01_115_091p4890.dat` | `091p4890_all594727.dat` | `d4b270af7d468e0cb960a7b8a1e821a7e5565e65c7f9cdd2596ac325e63ae415` |
| `01_116_090p4890.dat` | `090p4890_all594726.dat` | `fdff650c5d456acb17b8d145c38c0bc0929eccd291570e39d734711bfd2ccb35` |
| `01_117_089p4800.dat` | `089p4800_all594725.dat` | `a9a99d3e263c724b28b8b945b30e7846101952a87cad1458138e43a8adca77fe` |
| `01_118_088p4620.dat` | `088p4620_all594724.dat` | `a5971a3ea8bd0c09c26df43e41f00ba736066fc4d8d052b74b7196f0658780ef` |
| `01_119_087p4450.dat` | `087p4450_all594723.dat` | `6fe2f51b48a833d73b7be41dab21f6cda08a054dcb817a9601671c323f8d988e` |
| `01_120_086p4230.dat` | `086p4230_all594722.dat` | `c69586ac805e3af61a33d90b87e635e7f895b724c78f32f02211b28203fe4a13` |
| `01_121_085p3880.dat` | `085p3880_all594721.dat` | `356f9e9f7f7d96f760a789bb577e15d5e42ede954fffaefb21fbc6cc8c8e1424` |
| `01_122_084p3500.dat` | `084p3500_all594720.dat` | `5546c302c3af0bd2bb86386677de6e13c30a8808fca1271631cb228a7f4d650f` |
| `01_123_083p2780.dat` | `083p2780_all594719.dat` | `ab54111a4bad28e9b194ea9c79b824204b9fe57cd2e3592c9037d2217118e957` |
| `01_124_082p1890.dat` | `082p1890_all594718.dat` | `b5426601315463137a772b5a2f38cc75bfca98a567d576b24ca4cc53c2721933` |
| `01_125_081p1590.dat` | `081p1590_all594717.dat` | `0d8bfe903fe180e35e3ab9644d9ae95290807d660c0bd555186fc782091c9311` |
| `01_126_080p1810.dat` | `080p1810_all594716.dat` | `f436500faab79ac06a477f25279e666fc395aa1309f6206c4cfc370e5ab236dc` |
| `01_127_079p2110.dat` | `079p2110_all594715.dat` | `565eb4a52e8001ab11d847cabe6c71db3de5288b55044202d1bead9792dc96aa` |
| `01_128_078p2390.dat` | `078p2390_all594714.dat` | `32338a8411205faf0cdbb6c740df2867df4140f25564f687a87ed4f9e6b8457d` |
| `01_129_077p2590.dat` | `077p2590_all594713.dat` | `9f6ed717261d3de98b96991b91ca1fb2b54eca19b47ec16838867caef8915dbb` |
| `01_130_076p2370.dat` | `076p2370_all594712.dat` | `61a7e8264179201cf1419b47c7ae62cbea5ce243810c7415e974efee7f58948f` |
| `01_131_075p2470.dat` | `075p2470_all594711.dat` | `641c94352867e68da1ac3169da18b4b95e5fcb04356bc23f6bcbcc2393546968` |
| `01_132_074p2460.dat` | `074p2460_all594710.dat` | `f8523d6cc3107326f4336d080b447d1ba2c6a065e51189ea14fa01401871f7da` |
| `01_133_073p2490.dat` | `073p2490_all594709.dat` | `0d2b0add7aa63374321bcadeb41c09b21b1619cba288b9595d6b0cd1abf3fdad` |
| `01_134_072p2520.dat` | `072p2520_all594708.dat` | `d0591e7013ac0001709d1d1b21f9fa3d9be0ca6f0b0f2101ebecf861b4da3728` |
| `01_135_071p2550.dat` | `071p2550_all594707.dat` | `803b7a6ff8dd28c8f728105f00ca2cee7e73cc53137ba96de8974282143e975d` |
| `01_136_070p2250.dat` | `070p2250_all594706.dat` | `798255d0b928feaead4de0698608821eb06915c5a4dd67b99a4815986b9557a1` |
| `01_137_069p2340.dat` | `069p2340_all594705.dat` | `be0e5eabb2dcdf28b310958cda178b9777e974370c651e4f9d792adc049ef4b0` |
| `01_138_068p2110.dat` | `068p2110_all594704.dat` | `0c9777ed8db46f31ebef1aa1c4b8ffb59f01208158e492151a65aa83770793d4` |
| `01_139_067p1860.dat` | `067p1860_all594703.dat` | `67e114cf9eb3ac20e1325b2271e20c9fa612ace8188d0056aecd232545054cf0` |
| `01_140_066p2090.dat` | `066p2090_all594702.dat` | `29daac593288f93fb1c6f3c9633c3306571c1ab66bb37f3dcc64f606ab0a9e35` |
| `01_141_065p2420.dat` | `065p2420_all594701.dat` | `fad943baa9b1621d072a1a2ffccc85e3091000062a45e2abf33637d5a002fc80` |
| `01_142_064p2810.dat` | `064p2810_all594700.dat` | `fd6f185b182b286b474bca2959a1a74c05125b7b6da907e1c1fc4f6b64119738` |
| `01_143_063p2750.dat` | `063p2750_all594699.dat` | `67f4d6e158ec69618c5be22eb762be95da14e754a0cfb5378dfa12518116d94e` |
| `01_144_062p3420.dat` | `062p3420_all594698.dat` | `ed46ce55bfc090d19cff03c8583c977b76beea36d3ca9c73dc7fb443106c4dd0` |
| `01_145_061p3970.dat` | `061p3970_all594697.dat` | `7a2da67d3d162992697ae55962ec0b05f4dc23df10a487fe3d3293e66d312779` |
| `01_146_060p4590.dat` | `060p4590_all594696.dat` | `6ae57bb627d9d02c5ff29b2c704252a8d3a6db30740e3c3ef15176f1b8df12d0` |
| `01_147_059p5330.dat` | `059p5330_all594695.dat` | `795069a1c843c39047fa93a06d5470de4a455a1766ac46f3256dc969b10c6be4` |
| `01_148_058p6120.dat` | `058p6120_all594694.dat` | `1b01909c754668e190702a9e431c1e6261ade0bde50c7c2ff2732b3c4c262e7b` |
| `01_149_057p6970.dat` | `057p6970_all594693.dat` | `c669aa6aa7081b786c150c8f6b0ba3e85d25e637e907ba4f0b12ceee4b532d92` |
| `01_150_056p7860.dat` | `056p7860_all594692.dat` | `11d5df33f66162035b7475748d6f0eb50fef402628e35baef9527ccb86999dcc` |
| `01_151_055p8750.dat` | `055p8750_all594691.dat` | `6d0fcc54e30995618e087169d843308e2edcf43198da06723237e67eb2bae203` |
| `01_152_054p9730.dat` | `054p9730_all594690.dat` | `fc0630582ea6a255ff3933ab0db9a5a6102dba721ccbf5edfb4727403790f15a` |
| `01_153_054p0730.dat` | `054p0730_all594689.dat` | `f5cb618b08438919701e21e20051c3aa95cd3d48aadfdfedf5a2699b7f4da0e0` |
| `01_154_053p1720.dat` | `053p1720_all594688.dat` | `b1a9779c8a27da47bb1975645c7257101878758e16c1f5ea40b8a94f4f97f0a9` |
| `01_155_052p3450.dat` | `052p3450_all594687.dat` | `c6ddfe0309c55ce450cdb1b9a0a009b1dd2a66b0616b3f39f911bc86fd64cc19` |
| `01_156_051p8630.dat` | `051p8630_all594685.dat` | `afd9c3153047f2348f032054326c34b7d00231e7a55be6ccafe0b9237c56602e` |
| `01_157_051p8610.dat` | `051p8610_all594684.dat` | `811d12ff3ce0b8a2f0810233572120f3b7e4a9aa1f37dc1004b1caa498b0a2c8` |
| `01_158_051p8530.dat` | `051p8530_all594686.dat` | `71fb1da8bf9ae6c13fb7e12305c7dbcdfab4eb55cb79c4bbd9fd679404bd9b25` |
| `01_159_051p8480.dat` | `051p8480_all594683.dat` | `fa790d2e6485682af832719cf2c4072f4299677bffa67e71159b9ac4a1d754e0` |
| `01_160_051p7720.dat` | `051p7720_all594682.dat` | `f7de52240ea61be6602658e7ba18202c11c469cebb1c8cedca0b2184262d3b02` |
| `01_161_051p3070.dat` | `051p3070_all594681.dat` | `180edbe3e0f475f2238d43739ab946bacec6475c3e9286a81d66679128754cad` |
| `01_162_050p4140.dat` | `050p4140_all594680.dat` | `145b3d0e82b0324eca2fc3da02ee15b890114e41a7883c7f70e0058a430f00f3` |
| `01_163_049p5100.dat` | `049p5100_all594679.dat` | `3f72afac921f939272a2e2af875c0d96fb6721099a6467273fee134bc0368928` |
| `01_164_048p5780.dat` | `048p5780_all594678.dat` | `6a9d1c4cfd9580d02ba206130b7973eb3781151dbc8bb7fdbfeb9d27b0ee8322` |
| `01_165_047p6520.dat` | `047p6520_all594677.dat` | `a2867a6a962247b746e69d2f2e46b270cf2de1cc60488c203acf4e1bb8184ee6` |
| `01_166_046p7410.dat` | `046p7410_all594676.dat` | `3849f29a274b577cf3bf7dea5b8370f5a0a8fb49eaf51c11c227b09c03e176e9` |
| `01_167_045p8280.dat` | `045p8280_all594675.dat` | `15c3ba1248fa9b1da9d5616bab289a407916afd890977ef6e6d50fc1bf5b680b` |
| `01_168_044p8800.dat` | `044p8800_all594674.dat` | `552f1bf8b43ed4f666ae6d6f3f5bbbe5b6ca21e4c139f671a296cc77441456fd` |
| `01_169_043p9300.dat` | `043p9300_all594673.dat` | `0be66f9dc0700716aa29604596dd75487e2efe9d58388714e7a378cd805b8dbb` |
| `01_170_042p9980.dat` | `042p9980_all594672.dat` | `3628fdb9bac6543ff7fe9fa53699fb248ff5c2cc6062af77b62299df763f5388` |
| `01_171_042p0250.dat` | `042p0250_all594671.dat` | `f50598a9269d4813b03ada3e7bd547985b41b61b07d39a313a51c79b2e677417` |
| `01_172_041p0850.dat` | `041p0850_all594670.dat` | `d2a1b99b09c75c58f265a3d33f7b33142c69be94f79bf72273936728402a9e85` |
| `01_173_040p1430.dat` | `040p1430_all594669.dat` | `16719890588360875a8e29e5ad517d520817150005ca0f667bcfc5c1a6e3f83f` |
| `01_174_039p1600.dat` | `039p1600_all594668.dat` | `858f0d0691d0a4aae9ffa7896f272c6b107aae9311b2ec09ba306dd268ac67a3` |
| `01_175_038p1900.dat` | `038p1900_all594667.dat` | `2920f400245c5f222141845c311f8f48a17d47d28625a50ade7147b2edf527ac` |
| `01_176_037p2260.dat` | `037p2260_all594666.dat` | `223a0d456b85ea38cd139722e6482e803191eafdec6ab3c34eaafa143b71825c` |
| `01_177_036p1860.dat` | `036p1860_all594665.dat` | `0a211d751c98a86b8f85214a5ad4b48a1f8c0d2c16dd60ef998e4182205065ae` |
| `01_178_035p1750.dat` | `035p1750_all594664.dat` | `af916d96ce75e102756cca98dbf09473663989147953d17aed224bcad72e09ce` |
| `01_179_034p1880.dat` | `034p1880_all594663.dat` | `99fea8ce6cba98bc3c37edd7fb255f858698cf64b845ae67fdd4850da4432936` |
| `01_180_033p1380.dat` | `033p1380_all594662.dat` | `a9b329e53a957098d81cc5d38d11c3a440625b3a380884681385b4dec4b936ac` |
| `01_181_032p1420.dat` | `032p1420_all594661.dat` | `fcf8e21e2bbeefed7ad2532b25c7f3d3b362f9a762c4a33765816ba65654bc23` |
| `01_182_031p0960.dat` | `031p0960_all594660.dat` | `9c3b32a4a53f9967500ecfd3a1e822cafbd146c5e664ae93a02021a5a751348a` |
| `01_183_030p1220.dat` | `030p1220_all594659.dat` | `554adc14a1c3eaa81954652491d943282e9d74791e03e48614fa6c487a47371f` |
| `01_184_029p1170.dat` | `029p1170_all594658.dat` | `f07f3b6f226196a0a540b56dd213d8a940e0f9af73f942dacff2ed38568e1893` |
| `01_185_028p1190.dat` | `028p1190_all594657.dat` | `8f1e7f28cfee9d5c5a48bb3e8ebd732051dcea04a0703606c8ee1b05ef7d6fc0` |
| `01_186_027p1230.dat` | `027p1230_all594656.dat` | `be0a44ea7d98589c595850449f09fab571c4fdfd1862306b4802de161edf2f12` |
| `01_187_026p2390.dat` | `026p2390_all594655.dat` | `1eb3ac63a473cff2086a403205c2bb474f5f0ef9d6a708904aab0de22d02a639` |
| `01_188_025p4280.dat` | `025p4280_all594654.dat` | `affcd4fd5f81520274b8531feea351de3e962a0ced130ba678e03fc7fe2df3dd` |
| `01_189_024p3610.dat` | `024p3610_all594653.dat` | `2154e677da2ee707faa938e08ca96592083260aea7a0e1304f20d642ebf71d98` |
| `01_190_023p3090.dat` | `023p3090_all594652.dat` | `e638dadf40777267b1df6dec1a8546ad09d502e3be21e17ce21e6f6e0c6e3d5c` |
| `01_191_022p3220.dat` | `022p3220_all594651.dat` | `3333d2b8773c4cff72ecba22aaa9eb80a28710f3bcabd5b502f9dc6b8adb0f30` |
| `01_192_021p2820.dat` | `021p2820_all594650.dat` | `0e21920dd2873d03a5d32600c395176ea7c79c6e2dc859714bc1f966657122be` |
| `01_193_020p4790.dat` | `020p4790_all594649.dat` | `58eea13391e47dc197234d4cf86625457d9afd03eb445634acff4e8c14963749` |
| `01_194_020p1780.dat` | `020p1780_all594648.dat` | `b635dd0fdfdc2c39b00ade3208124d2a32e5aba94acbbdae878660feec0467ef` |
| `01_195_019p4400.dat` | `019p4400_all594642.dat` | `b5f864f844d048c10e094376fdb45064224e0bdbf59e80b0f3bd8854b93edfd7` |
| `01_196_018p3620.dat` | `018p3620_all594647.dat` | `197abcbd8f7009d3d18883f940476a11a90a315f55ddbf6bcaf492718234f506` |
| `01_197_017p5110.dat` | `017p5110_all594636.dat` | `c11ee50b1d42c44c4395f898a6292e24b8b33fcca56b2773c147ddb21fe9bc03` |
| `01_198_017p3310.dat` | `017p3310_all594646.dat` | `5240bb3c60d5ec47cc8293a2744e2dd912419b1fd939fb4b0a1631e244eaa482` |
| `01_199_017p2190.dat` | `017p2190_all594645.dat` | `42e0c10b3539ef0ce163441e324e5a9e65de623227407a7b8b5fd2a8f809d8bb` |
| `01_200_015p6390.dat` | `015p6390_all594643.dat` | `0fcc9d239dd453fe4efd2d1e8c5f7b5c1243d15afcd43a8368f8ea0f38b2d281` |
| `01_201_015p5080.dat` | `015p5080_all594644.dat` | `cb67460aaaa84cec92ba272d82b064c32dd1b89846242bfbc3ff37b890243c72` |
| `01_202_014p6330.dat` | `014p6330_all594641.dat` | `7f4ab33b8f3af382b7ba0a031277537a1cf5b914e6214b0381e85f53d1a8ebca` |
| `01_203_014p3990.dat` | `014p3990_all594637.dat` | `767ab97d10200d0a765d5d8cdbaadb81701353664d633ad8fd66b61f22a63aa9` |
| `01_204_012p0890.dat` | `012p0890_all594639.dat` | `3beeac4a136115f678a4614e0197cd14d4e0dbde5058cce6c175584c8a085a98` |
| `01_205_011p8600.dat` | `011p8600_all594638.dat` | `6f22f10f22c40615913ea03ea89e9f960a0b2fcf7b8c620a404a1c645de0622b` |
| `01_206_011p1240.dat` | `011p1240_all594640.dat` | `c65092a5c0dd5d48c7a2c771035f7da352af063a557d8f138adf5c2ba0f5e192` |
| `01_207_010p5190.dat` | `010p5190_all594635.dat` | `4a8049e79eafaf6ccf262063990e1444809cf7d8bfad0df5845b1b8c28471717` |
| `01_208_008p5330.dat` | `008p5330_all594634.dat` | `5341fbb0f29f85b224537b955a02b7d86e726cf438a3012a4059e47d37d36acc` |
| `01_209_002p4210.dat` | `002p4210_all594633.dat` | `5c685cd0582acb66231e3dc690c993ab2275a5abf8156bcc99af46b698761a90` |
| `01_210_002p3820.dat` | `002p3820_all594629.dat` | `24925b6fc608565eb650ab9e5ffd0dbfbe1503fc338e631292781e8eb7e38789` |
| `01_211_002p3630.dat` | `002p3630_all594632.dat` | `ecc507091c34d2574bbb613ae2aa6d5bb1ac63601b9496afa4bc8dd09a15e994` |
| `01_212_002p3560.dat` | `002p3560_all594630.dat` | `c0a6cc202b237504a7627ea17a15fc672d5fdc52663c86d33086c980e1e2647d` |
| `01_213_002p3440.dat` | `002p3440_all594631.dat` | `eb0b0ebdefb0b2225cebd3d7c244d5c94132b181cd367bbba001841f89961578` |

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; a refused step on a
magnetic moment is retried at the length a quadratic model of the residual predicts. Measured with `python -m edi fit
--report machine --verbosity full` linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 6 → 8. No
`reference` value moved.

**Re-pinned 2026-12-25.** The starting files have the new names of the profile terms, and the engine moved on. Measured
with `python -m edi fit --report machine --verbosity full` linked against crysta `4722d56e`, `OMP_NUM_THREADS=1`; the
Python library and the app end at the same numbers: iterations 8 → 9; reduced_chi_square 4.322075055 → 4.32250325,
9.9·10⁻⁵ higher, within what the stop rules tell apart. No `reference` value moved.

**Re-pinned 2026-12-30.** The pinned crysta program at `2f5fbbb268c5b8c107dd03dd9259ade3d348b6dd` fitted the
exact staged template with `crysta fit <copy> --dry --verbosity full` and `OMP_NUM_THREADS=1`.
The edi run agreed at machine-report precision. `iterations` 9 → 4, `reduced_chi_square` 4.32250325 → 4.322556144.
The original reference quantities and all comparison bounds still apply.
Raw crysta record SHA-256 `904bbe82d8bb9d0a5dd5580c937d705cfa10877c4c10dccc4a1fc53f2954d90c`.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 44 | 45 |
| reduced χ² | 4.323 | 3.908 |
| R<sub>wp</sub> | 4.37 % | 4.16 % |

The numbers are those of the last pattern fitted, at 497.379 K.

U, V, W, Y and the shared S/L and D/L are held at new values, 0.20643, −0.4441, 0.32317°², 0.03431° and 0.05551. These replace the ones named above.
