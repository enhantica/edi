// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_PARAMETER_SPEC_HPP
#define EDI_PARAMETER_SPEC_HPP

#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

// The per-parameter-kind metadata substrate — diffraction-lib `Parameter` parity (units /
// validator / display / tags) as one committed, hand-written table (~40 rows do not pay
// for build machinery). Each spec is a static constant; model constructors attach a
// pointer to every Parameter field they build, so the metadata is shared, never duplicated
// per copy. The `.edi`/CIF readers and the writer reference these constants instead of
// string literals — that is what makes the table load-bearing rather than decorative.

namespace edi {

// Numeric admissible-range validator (the only validator class edi's all-float parameters
// need; enum membership is carried by typed enums). Unbounded sides are +/-infinity.
// Edits and factories enforce the declared ranges. Loading warns about saved values outside them.
// Magnetic moment components also enforce their range when relations or a fit write values.
struct ParameterRange {
    double min;
    double max;
};

// One parameter kind's declared metadata. Tag lists are ORDERED (upstream's TagSpec shape at
// diffraction-lib 0ffba46f, origin/master): the FIRST name is canonical and is the only spelling a writer
// emits; EVERY listed name is accepted on read. An empty units string is not representable by
// construction — a unitless quantity declares "dimensionless" explicitly.
struct ParameterSpec {
    const char* category{};   // e.g. "cell", "peak" — uid is "<category>.<name>"
    const char* name{};       // leaf name, e.g. "broad_gauss_sigma_0"
    const char* units{};      // normalised code, upstream vocabulary (e.g. "microseconds_squared")
    ParameterRange range{};   // admissible values, +/-inf when unbounded
    std::span<const char* const> edi_names;  // ordered; [0] canonical
    std::span<const char* const> cif_names;  // ordered; [0] canonical; may be empty
};

// The full committed table and every named spec are defined INLINE below (no dedicated
// TU): the hidden C++ probes compile fixed lists of core sources, so the substrate must
// not add a translation unit they would have to name.


namespace detail {
inline constexpr double kInf = std::numeric_limits<double>::infinity();
inline constexpr ParameterRange kUnbounded{-kInf, kInf};

// Tag storage. One static array per list; spans in the specs point here.
inline constexpr const char* kCellLengthA[] = {"_cell.length_a"};
inline constexpr const char* kCellLengthB[] = {"_cell.length_b"};
inline constexpr const char* kCellLengthC[] = {"_cell.length_c"};
inline constexpr const char* kCellAngleAlpha[] = {"_cell.angle_alpha"};
inline constexpr const char* kCellAngleBeta[] = {"_cell.angle_beta"};
inline constexpr const char* kCellAngleGamma[] = {"_cell.angle_gamma"};
inline constexpr const char* kFractX[] = {"_atom_site.fract_x"};
inline constexpr const char* kFractY[] = {"_atom_site.fract_y"};
inline constexpr const char* kFractZ[] = {"_atom_site.fract_z"};
inline constexpr const char* kOccupancy[] = {"_atom_site.occupancy"};
inline constexpr const char* kAdpIso[] = {"_atom_site.adp_iso"};
inline constexpr const char* kAdpIsoCif[] = {"_atom_site.B_iso_or_equiv", "_atom_site.U_iso_or_equiv"};
inline constexpr const char* kAdp11[] = {"_atom_site_aniso.adp_11"};
inline constexpr const char* kAdp22[] = {"_atom_site_aniso.adp_22"};
inline constexpr const char* kAdp33[] = {"_atom_site_aniso.adp_33"};
inline constexpr const char* kAdp12[] = {"_atom_site_aniso.adp_12"};
inline constexpr const char* kAdp13[] = {"_atom_site_aniso.adp_13"};
inline constexpr const char* kAdp23[] = {"_atom_site_aniso.adp_23"};
inline constexpr const char* kMomentX[] = {"_atom_site_moment.crystalaxis_x"};
inline constexpr const char* kMomentY[] = {"_atom_site_moment.crystalaxis_y"};
inline constexpr const char* kMomentZ[] = {"_atom_site_moment.crystalaxis_z"};
inline constexpr const char* kMomentModulus[] = {"_atom_site_moment.spherical_modulus"};
inline constexpr const char* kMomentPolar[] = {"_atom_site_moment.spherical_polar"};
inline constexpr const char* kMomentAzimuthal[] = {"_atom_site_moment.spherical_azimuthal"};
inline constexpr const char* kFormFactorJ2[] = {"_magnetic_form_factor.j2_coefficient"};
inline constexpr const char* kFormFactorJ2Cif[] = {"_edi_magnetic_form_factor.j2_coefficient"};
inline constexpr const char* kFormFactorJ4[] = {"_magnetic_form_factor.j4_coefficient"};
inline constexpr const char* kFormFactorJ4Cif[] = {"_edi_magnetic_form_factor.j4_coefficient"};
inline constexpr const char* kFormFactorJ6[] = {"_magnetic_form_factor.j6_coefficient"};
inline constexpr const char* kFormFactorJ6Cif[] = {"_edi_magnetic_form_factor.j6_coefficient"};
inline constexpr const char* kMagneticMode[] = {"_iso_magneticmode.value"};
inline constexpr const char* kDisplaciveMode[] = {"_iso_displacivemode.value"};
inline constexpr const char* kOccupancyMode[] = {"_iso_occupancymode.value"};
inline constexpr const char* kStrainMode[] = {"_iso_strainmode.value"};
inline constexpr const char* kRiseAlpha0[] = {"_instrument_profile.rise_alpha_0"};
inline constexpr const char* kRiseAlpha0Cif[] = {"_easydiffraction_peak.rise_alpha_0"};
inline constexpr const char* kRiseAlpha1[] = {"_instrument_profile.rise_alpha_1"};
inline constexpr const char* kRiseAlpha1Cif[] = {"_easydiffraction_peak.rise_alpha_1"};
inline constexpr const char* kDecayBeta0[] = {"_instrument_profile.decay_beta_0"};
inline constexpr const char* kDecayBeta0Cif[] = {"_easydiffraction_peak.decay_beta_0"};
inline constexpr const char* kDecayBeta1[] = {"_instrument_profile.decay_beta_1"};
inline constexpr const char* kDecayBeta1Cif[] = {"_easydiffraction_peak.decay_beta_1"};
inline constexpr const char* kStorageKappa[] = {"_instrument_profile.storage_kappa"};  // no upstream spelling
inline constexpr const char* kGaussSigma0[] = {"_instrument_profile.broad_gauss_sigma_0"};
inline constexpr const char* kGaussSigma0Cif[] = {"_easydiffraction_peak.broad_gauss_sigma_0"};
inline constexpr const char* kGaussSigma1[] = {"_instrument_profile.broad_gauss_sigma_1"};
inline constexpr const char* kGaussSigma1Cif[] = {"_easydiffraction_peak.broad_gauss_sigma_1"};
inline constexpr const char* kGaussSigma2[] = {"_instrument_profile.broad_gauss_sigma_2"};
inline constexpr const char* kGaussSigma2Cif[] = {"_easydiffraction_peak.broad_gauss_sigma_2"};
inline constexpr const char* kLorentzGamma0[] = {"_instrument_profile.broad_lorentz_gamma_0"};
inline constexpr const char* kLorentzGamma0Cif[] = {"_easydiffraction_peak.broad_lorentz_gamma_0"};
inline constexpr const char* kLorentzGamma1[] = {"_instrument_profile.broad_lorentz_gamma_1"};
inline constexpr const char* kLorentzGamma1Cif[] = {"_easydiffraction_peak.broad_lorentz_gamma_1"};
inline constexpr const char* kLorentzGamma2[] = {"_instrument_profile.broad_lorentz_gamma_2"};
inline constexpr const char* kLorentzGamma2Cif[] = {"_easydiffraction_peak.broad_lorentz_gamma_2"};
inline constexpr const char* kGaussU[] = {"_instrument_profile.broad_gauss_u"};
inline constexpr const char* kGaussUCif[] = {"_easydiffraction_peak.broad_gauss_u"};
inline constexpr const char* kGaussV[] = {"_instrument_profile.broad_gauss_v"};
inline constexpr const char* kGaussVCif[] = {"_easydiffraction_peak.broad_gauss_v"};
inline constexpr const char* kGaussW[] = {"_instrument_profile.broad_gauss_w"};
inline constexpr const char* kGaussWCif[] = {"_easydiffraction_peak.broad_gauss_w"};
inline constexpr const char* kLorentzX[] = {"_instrument_profile.broad_lorentz_x"};
inline constexpr const char* kLorentzXCif[] = {"_easydiffraction_peak.broad_lorentz_x"};
inline constexpr const char* kLorentzY[] = {"_instrument_profile.broad_lorentz_y"};
inline constexpr const char* kLorentzYCif[] = {"_easydiffraction_peak.broad_lorentz_y"};
inline constexpr const char* kLorentzZ[] = {"_instrument_profile.broad_lorentz_z"};
inline constexpr const char* kLorentzZCif[] = {"_easydiffraction_peak.broad_lorentz_z"};
inline constexpr const char* kMixingEta0[] = {"_peak_profile.mixing_eta_0"};  // no upstream spelling
inline constexpr const char* kMixingEta1[] = {"_peak_profile.mixing_eta_1"};
// The CW asymmetry coefficients, carried only by the declaring `_peak_profile.function`.
inline constexpr const char* kAsymFcj1[] = {"_instrument_profile.asym_fcj_sl"};
inline constexpr const char* kAsymFcj1Cif[] = {"_easydiffraction_peak.asym_fcj_1"};
inline constexpr const char* kAsymFcj2[] = {"_instrument_profile.asym_fcj_dl"};
inline constexpr const char* kAsymFcj2Cif[] = {"_easydiffraction_peak.asym_fcj_2"};
inline constexpr const char* kAsymBebaA0[] = {"_instrument_profile.asym_bb_a0"};
inline constexpr const char* kAsymBebaA0Cif[] = {"_easydiffraction_peak.asym_beba_a0"};
inline constexpr const char* kAsymBebaB0[] = {"_instrument_profile.asym_bb_b0"};
inline constexpr const char* kAsymBebaB0Cif[] = {"_easydiffraction_peak.asym_beba_b0"};
inline constexpr const char* kAsymBebaA1[] = {"_instrument_profile.asym_bb_a1"};
inline constexpr const char* kAsymBebaA1Cif[] = {"_easydiffraction_peak.asym_beba_a1"};
inline constexpr const char* kAsymBebaB1[] = {"_instrument_profile.asym_bb_b1"};
inline constexpr const char* kAsymBebaB1Cif[] = {"_easydiffraction_peak.asym_beba_b1"};
inline constexpr const char* kAsymBebaLimit[] = {"_instrument_profile.asym_bb_limit"};  // no upstream spelling
inline constexpr const char* kDtofOffset[] = {"_instrument.calib_d_to_tof_offset"};
inline constexpr const char* kDtofOffsetCif[] = {"_instr.d_to_tof_offset"};
inline constexpr const char* kDtofLinear[] = {"_instrument.calib_d_to_tof_linear"};
inline constexpr const char* kDtofLinearCif[] = {"_instr.d_to_tof_linear"};
inline constexpr const char* kDtofQuadratic[] = {"_instrument.calib_d_to_tof_quadratic"};
inline constexpr const char* kDtofQuadraticCif[] = {"_instr.d_to_tof_quad"};
inline constexpr const char* kDtofReciprocal[] = {"_instrument.calib_d_to_tof_reciprocal"};
inline constexpr const char* kDtofReciprocalCif[] = {"_instr.d_to_tof_recip"};
inline constexpr const char* kWavelength[] = {"_instrument.setup_wavelength"};
inline constexpr const char* kWavelengthCif[] = {"_diffrn_radiation_wavelength.value", "_instr.wavelength"};
inline constexpr const char* kTwothetaBank[] = {"_instrument.setup_twotheta_bank"};
inline constexpr const char* kTwothetaBankCif[] = {"_instr.2theta_bank"};
inline constexpr const char* kTwothetaOffset[] = {"_instrument.calib_twotheta_offset"};
inline constexpr const char* kTwothetaOffsetCif[] = {"_pd_calib.2theta_offset", "_instr.2theta_offset"};
inline constexpr const char* kSampleDisplacement[] = {"_instrument.calib_sample_displacement"};
inline constexpr const char* kSampleDisplacementCif[] = {"_instr.sample_displacement"};
inline constexpr const char* kSampleTransparency[] = {"_instrument.calib_sample_transparency"};
inline constexpr const char* kSampleTransparencyCif[] = {"_instr.sample_transparency"};
inline constexpr const char* kPolarizationCoefficient[] = {"_instrument.setup_polarization_coefficient"};
inline constexpr const char* kPolarizationCoefficientCif[] = {"_instr.polarization_coefficient"};
inline constexpr const char* kMonochromatorTwotheta[] = {"_instrument.setup_monochromator_twotheta"};
inline constexpr const char* kMonochromatorTwothetaCif[] = {"_instr.monochromator_twotheta"};
inline constexpr const char* kWavelength2[] = {"_instrument.setup_wavelength_2"};
inline constexpr const char* kWavelength2Cif[] = {"_instr.wavelength_2"};
inline constexpr const char* kWavelengthRatio[] = {"_instrument.setup_wavelength_2_to_1_ratio"};
inline constexpr const char* kWavelengthRatioCif[] = {"_instr.wavelength_2_to_1_ratio"};
inline constexpr const char* kScale[] = {"_linked_structure.scale"};
inline constexpr const char* kLinkExtinction[] = {"_linked_structure.extinction"};
inline constexpr const char* kScaleCif[] = {"_easydiffraction_sc_crystal_block.scale", "_sc_crystal_block.scale"};
inline constexpr const char* kBackgroundIntensity[] = {"_background.intensity"};
inline constexpr const char* kBackgroundIntensityCif[] = {"_pd_background.line_segment_intensity",
                                                   "_pd_background_line_segment_intensity"};
inline constexpr const char* kExtractedIntensity[] = {"_extracted_intensity.f_squared"};
inline constexpr const char* kSpecialSigma0[] = {"_special_reflection.broad_gauss_sigma_0"};
inline constexpr const char* kSpecialGamma0[] = {"_special_reflection.broad_lorentz_gamma_0"};
inline constexpr const char* kSpecialOffset[] = {"_special_reflection.calib_d_to_tof_offset"};
inline constexpr const char* kExtractedIntensityCif[] = {"_edi_extracted_intensity.f_squared"};
inline constexpr const char* kBackgroundCoef[] = {"_background.coef"};
inline constexpr const char* kBackgroundCoefCif[] = {"_pd_background.Chebyshev_coef"};
inline constexpr const char* kAbscor1[] = {"_absorption.abscor1"};
inline constexpr const char* kMuR[] = {"_absorption.mu_r"};
inline constexpr const char* kRoughness0[] = {"_surface_roughness.suortti_a"};
inline constexpr const char* kRoughness0Cif[] = {"_edi_surface_roughness.suortti_a"};
inline constexpr const char* kRoughness1[] = {"_surface_roughness.suortti_b"};
inline constexpr const char* kRoughness1Cif[] = {"_edi_surface_roughness.suortti_b"};
inline constexpr const char* kRoughness2[] = {"_surface_roughness.pitschke_a"};
inline constexpr const char* kRoughness2Cif[] = {"_edi_surface_roughness.pitschke_a"};
inline constexpr const char* kRoughness3[] = {"_surface_roughness.pitschke_b"};
inline constexpr const char* kRoughness3Cif[] = {"_edi_surface_roughness.pitschke_b"};
inline constexpr const char* kExtinctionDomainRadius[] = {"_extinction.domain_radius"};
inline constexpr const char* kExtinctionDomainRadiusCif[] = {"_easydiffraction_extinction.domain_radius"};
inline constexpr const char* kExtinctionMosaicSpread[] = {"_extinction.mosaic_spread"};
inline constexpr const char* kExtinctionMosaicSpreadCif[] = {"_easydiffraction_extinction.mosaic_spread"};
inline constexpr const char* kExtinctionCrystalRadius[] = {"_extinction.crystal_radius"};
inline constexpr const char* kExtinctionCrystalRadiusCif[] = {"_easydiffraction_extinction.crystal_radius"};
inline constexpr const char* kExtinctionCoefficient[] = {"_extinction.coefficient"};
inline constexpr const char* kExtinctionCoefficientCif[] = {"_easydiffraction_extinction.coefficient"};
inline constexpr const char* kExtinctionCoefficient11[] = {"_extinction.coefficient_11"};
inline constexpr const char* kExtinctionCoefficient11Cif[] = {"_easydiffraction_extinction.coefficient_11"};
inline constexpr const char* kExtinctionCoefficient22[] = {"_extinction.coefficient_22"};
inline constexpr const char* kExtinctionCoefficient22Cif[] = {"_easydiffraction_extinction.coefficient_22"};
inline constexpr const char* kExtinctionCoefficient33[] = {"_extinction.coefficient_33"};
inline constexpr const char* kExtinctionCoefficient33Cif[] = {"_easydiffraction_extinction.coefficient_33"};
inline constexpr const char* kExtinctionCoefficient12[] = {"_extinction.coefficient_12"};
inline constexpr const char* kExtinctionCoefficient12Cif[] = {"_easydiffraction_extinction.coefficient_12"};
inline constexpr const char* kExtinctionCoefficient13[] = {"_extinction.coefficient_13"};
inline constexpr const char* kExtinctionCoefficient13Cif[] = {"_easydiffraction_extinction.coefficient_13"};
inline constexpr const char* kExtinctionCoefficient23[] = {"_extinction.coefficient_23"};
inline constexpr const char* kExtinctionCoefficient23Cif[] = {"_easydiffraction_extinction.coefficient_23"};
inline constexpr const char* kMuRCif[] = {"_easydiffraction_absorption.mu_r"};
inline constexpr const char* kMarchR[] = {"_preferred_orientation.march_r"};
inline constexpr const char* kMarchRCif[] = {"_pd_pref_orient_March_Dollase.r", "_pref_orient.march_r"};
inline constexpr const char* kMarchRandomFract[] = {"_preferred_orientation.march_random_fract"};
inline constexpr const char* kMarchRandomFractCif[] = {
    "_easydiffraction_pref_orient.march_random_fract", "_pref_orient.march_random_fract"};
// ADR-0129: the instrument resolution items edi adds (crysta dictionary rows, family tof-crossover, the TCH Z
// and the two correction categories).
inline constexpr const char* kResPeakCorrectionRiseAlpha0[] = {"_peak_correction.rise_alpha_0"};
inline constexpr const char* kResPeakCorrectionRiseAlpha0Cif[] = {"_edi_peak_correction.rise_alpha_0"};
inline constexpr const char* kResPeakCorrectionRiseAlpha1[] = {"_peak_correction.rise_alpha_1"};
inline constexpr const char* kResPeakCorrectionRiseAlpha1Cif[] = {"_edi_peak_correction.rise_alpha_1"};
inline constexpr const char* kResPeakCorrectionDecayBeta0[] = {"_peak_correction.decay_beta_0"};
inline constexpr const char* kResPeakCorrectionDecayBeta0Cif[] = {"_edi_peak_correction.decay_beta_0"};
inline constexpr const char* kResPeakCorrectionDecayBeta1[] = {"_peak_correction.decay_beta_1"};
inline constexpr const char* kResPeakCorrectionDecayBeta1Cif[] = {"_edi_peak_correction.decay_beta_1"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma0[] = {"_peak_correction.broad_gauss_sigma_0"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma0Cif[] = {"_edi_peak_correction.broad_gauss_sigma_0"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma1[] = {"_peak_correction.broad_gauss_sigma_1"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma1Cif[] = {"_edi_peak_correction.broad_gauss_sigma_1"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma2[] = {"_peak_correction.broad_gauss_sigma_2"};
inline constexpr const char* kResPeakCorrectionBroadGaussSigma2Cif[] = {"_edi_peak_correction.broad_gauss_sigma_2"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma0[] = {"_peak_correction.broad_lorentz_gamma_0"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma0Cif[] = {"_edi_peak_correction.broad_lorentz_gamma_0"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma1[] = {"_peak_correction.broad_lorentz_gamma_1"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma1Cif[] = {"_edi_peak_correction.broad_lorentz_gamma_1"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma2[] = {"_peak_correction.broad_lorentz_gamma_2"};
inline constexpr const char* kResPeakCorrectionBroadLorentzGamma2Cif[] = {"_edi_peak_correction.broad_lorentz_gamma_2"};
inline constexpr const char* kResPeakCorrectionBroadGaussU[] = {"_peak_correction.broad_gauss_u"};
inline constexpr const char* kResPeakCorrectionBroadGaussUCif[] = {"_edi_peak_correction.broad_gauss_u"};
inline constexpr const char* kResPeakCorrectionBroadGaussV[] = {"_peak_correction.broad_gauss_v"};
inline constexpr const char* kResPeakCorrectionBroadGaussVCif[] = {"_edi_peak_correction.broad_gauss_v"};
inline constexpr const char* kResPeakCorrectionBroadGaussW[] = {"_peak_correction.broad_gauss_w"};
inline constexpr const char* kResPeakCorrectionBroadGaussWCif[] = {"_edi_peak_correction.broad_gauss_w"};
inline constexpr const char* kResPeakCorrectionBroadLorentzX[] = {"_peak_correction.broad_lorentz_x"};
inline constexpr const char* kResPeakCorrectionBroadLorentzXCif[] = {"_edi_peak_correction.broad_lorentz_x"};
inline constexpr const char* kResPeakCorrectionBroadLorentzY[] = {"_peak_correction.broad_lorentz_y"};
inline constexpr const char* kResPeakCorrectionBroadLorentzYCif[] = {"_edi_peak_correction.broad_lorentz_y"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofLinear[] = {"_instrument_correction.calib_d_to_tof_linear"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofLinearCif[] = {"_edi_instrument_correction.calib_d_to_tof_linear"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofQuadratic[] = {"_instrument_correction.calib_d_to_tof_quadratic"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofQuadraticCif[] = {"_edi_instrument_correction.calib_d_to_tof_quadratic"};
inline constexpr const char* kResInstrumentCalibDToTofThermalOffset[] = {"_instrument.calib_d_to_tof_thermal_offset"};
inline constexpr const char* kResInstrumentCalibDToTofThermalOffsetCif[] = {"_instr.calib_d_to_tof_thermal_offset"};
inline constexpr const char* kResInstrumentCalibDToTofThermalLinear[] = {"_instrument.calib_d_to_tof_thermal_linear"};
inline constexpr const char* kResInstrumentCalibDToTofThermalLinearCif[] = {"_instr.calib_d_to_tof_thermal_linear"};
inline constexpr const char* kResInstrumentCalibDToTofThermalReciprocal[] = {"_instrument.calib_d_to_tof_thermal_reciprocal"};
inline constexpr const char* kResInstrumentCalibDToTofThermalReciprocalCif[] = {"_instr.calib_d_to_tof_thermal_reciprocal"};
inline constexpr const char* kResInstrumentCalibCrossoverPosition[] = {"_instrument.calib_crossover_position"};
inline constexpr const char* kResInstrumentCalibCrossoverPositionCif[] = {"_instr.calib_crossover_position"};
inline constexpr const char* kResInstrumentCalibCrossoverWidth[] = {"_instrument.calib_crossover_width"};
inline constexpr const char* kResInstrumentCalibCrossoverWidthCif[] = {"_instr.calib_crossover_width"};
inline constexpr const char* kResPeakRiseEpithermal0[] = {"_instrument_profile.rise_time_epithermal_0"};
inline constexpr const char* kResPeakRiseEpithermal0Cif[] = {"_edi_instrument_profile.rise_time_epithermal_0"};
inline constexpr const char* kResPeakDecayEpithermal0[] = {"_instrument_profile.decay_time_epithermal_0"};
inline constexpr const char* kResPeakDecayEpithermal0Cif[] = {"_edi_instrument_profile.decay_time_epithermal_0"};
inline constexpr const char* kResPeakRiseEpithermal1[] = {"_instrument_profile.rise_time_epithermal_1"};
inline constexpr const char* kResPeakRiseEpithermal1Cif[] = {"_edi_instrument_profile.rise_time_epithermal_1"};
inline constexpr const char* kResPeakDecayEpithermal1[] = {"_instrument_profile.decay_time_epithermal_1"};
inline constexpr const char* kResPeakDecayEpithermal1Cif[] = {"_edi_instrument_profile.decay_time_epithermal_1"};
inline constexpr const char* kResPeakRiseThermal0[] = {"_instrument_profile.rise_time_thermal_0"};
inline constexpr const char* kResPeakRiseThermal0Cif[] = {"_edi_instrument_profile.rise_time_thermal_0"};
inline constexpr const char* kResPeakDecayThermal0[] = {"_instrument_profile.decay_time_thermal_0"};
inline constexpr const char* kResPeakDecayThermal0Cif[] = {"_edi_instrument_profile.decay_time_thermal_0"};
inline constexpr const char* kResPeakRiseThermal1[] = {"_instrument_profile.rise_time_thermal_1"};
inline constexpr const char* kResPeakRiseThermal1Cif[] = {"_edi_instrument_profile.rise_time_thermal_1"};
inline constexpr const char* kResPeakDecayThermal1[] = {"_instrument_profile.decay_time_thermal_1"};
inline constexpr const char* kResPeakDecayThermal1Cif[] = {"_edi_instrument_profile.decay_time_thermal_1"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalOffset[] = {"_instrument_correction.calib_d_to_tof_thermal_offset"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalOffsetCif[] = {"_edi_instrument_correction.calib_d_to_tof_thermal_offset"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalLinear[] = {"_instrument_correction.calib_d_to_tof_thermal_linear"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalLinearCif[] = {"_edi_instrument_correction.calib_d_to_tof_thermal_linear"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalReciprocal[] = {"_instrument_correction.calib_d_to_tof_thermal_reciprocal"};
inline constexpr const char* kResInstrumentCorrectionCalibDToTofThermalReciprocalCif[] = {"_edi_instrument_correction.calib_d_to_tof_thermal_reciprocal"};
inline constexpr const char* kResInstrumentCorrectionCalibCrossoverPosition[] = {"_instrument_correction.calib_crossover_position"};
inline constexpr const char* kResInstrumentCorrectionCalibCrossoverPositionCif[] = {"_edi_instrument_correction.calib_crossover_position"};
inline constexpr const char* kResInstrumentCorrectionCalibCrossoverWidth[] = {"_instrument_correction.calib_crossover_width"};
inline constexpr const char* kResInstrumentCorrectionCalibCrossoverWidthCif[] = {"_edi_instrument_correction.calib_crossover_width"};
inline constexpr const char* kResPeakCorrectionRiseEpithermal0[] = {"_peak_correction.rise_time_epithermal_0"};
inline constexpr const char* kResPeakCorrectionRiseEpithermal0Cif[] = {"_edi_peak_correction.rise_time_epithermal_0"};
inline constexpr const char* kResPeakCorrectionDecayEpithermal0[] = {"_peak_correction.decay_time_epithermal_0"};
inline constexpr const char* kResPeakCorrectionDecayEpithermal0Cif[] = {"_edi_peak_correction.decay_time_epithermal_0"};
inline constexpr const char* kResPeakCorrectionRiseEpithermal1[] = {"_peak_correction.rise_time_epithermal_1"};
inline constexpr const char* kResPeakCorrectionRiseEpithermal1Cif[] = {"_edi_peak_correction.rise_time_epithermal_1"};
inline constexpr const char* kResPeakCorrectionDecayEpithermal1[] = {"_peak_correction.decay_time_epithermal_1"};
inline constexpr const char* kResPeakCorrectionDecayEpithermal1Cif[] = {"_edi_peak_correction.decay_time_epithermal_1"};
inline constexpr const char* kResPeakCorrectionRiseThermal0[] = {"_peak_correction.rise_time_thermal_0"};
inline constexpr const char* kResPeakCorrectionRiseThermal0Cif[] = {"_edi_peak_correction.rise_time_thermal_0"};
inline constexpr const char* kResPeakCorrectionDecayThermal0[] = {"_peak_correction.decay_time_thermal_0"};
inline constexpr const char* kResPeakCorrectionDecayThermal0Cif[] = {"_edi_peak_correction.decay_time_thermal_0"};
inline constexpr const char* kResPeakCorrectionRiseThermal1[] = {"_peak_correction.rise_time_thermal_1"};
inline constexpr const char* kResPeakCorrectionRiseThermal1Cif[] = {"_edi_peak_correction.rise_time_thermal_1"};
inline constexpr const char* kResPeakCorrectionDecayThermal1[] = {"_peak_correction.decay_time_thermal_1"};
inline constexpr const char* kResPeakCorrectionDecayThermal1Cif[] = {"_edi_peak_correction.decay_time_thermal_1"};
inline constexpr const char* kSampleBroadeningLength1[] = {"_microstructure_shape.length_1"};
inline constexpr const char* kSampleBroadeningLength2[] = {"_microstructure_shape.length_2"};
inline constexpr const char* kSampleBroadeningLength3[] = {"_microstructure_shape.length_3"};
inline constexpr const char* kSampleBroadeningAngle1[] = {"_microstructure_shape.angle_1"};
inline constexpr const char* kSampleBroadeningAngle2[] = {"_microstructure_shape.angle_2"};
inline constexpr const char* kSampleBroadeningAngle3[] = {"_microstructure_shape.angle_3"};
inline constexpr const char* kSampleBroadeningSizeTau[] = {"_microstructure_shape.size_tau"};
inline constexpr const char* kSampleBroadeningSizeMixing[] = {"_microstructure.size_mixing"};
inline constexpr const char* kSampleBroadeningStrainMixing[] = {"_microstructure.strain_mixing"};
inline constexpr const char* kSampleBroadeningGaussSize[] = {"_microstructure.size_gauss"};
inline constexpr const char* kSampleBroadeningGaussStrain[] = {"_microstructure.strain_gauss"};
inline constexpr const char* kSampleBroadeningLorentzSize[] = {"_microstructure.size_lorentz"};
inline constexpr const char* kSampleBroadeningLorentzStrain[] = {"_microstructure.strain_lorentz"};
inline constexpr const char* kSizeCoefficientValue[] = {"_microstructure_size_coefficient.value"};
inline constexpr const char* kStrainCoefficientValue[] = {"_microstructure_strain_coefficient.value"};
}  // namespace detail

namespace spec {

// 99 Å admits long-axis cells such as W-type hexaferrites (c about 32 Å).
inline const ParameterSpec cell_length_a{"cell", "length_a", "angstroms", {0.0, 99.0}, detail::kCellLengthA, {}};
inline const ParameterSpec cell_length_b{"cell", "length_b", "angstroms", {0.0, 99.0}, detail::kCellLengthB, {}};
inline const ParameterSpec cell_length_c{"cell", "length_c", "angstroms", {0.0, 99.0}, detail::kCellLengthC, {}};
inline const ParameterSpec cell_angle_alpha{"cell", "angle_alpha", "degrees", {0.0, 180.0}, detail::kCellAngleAlpha, {}};
inline const ParameterSpec cell_angle_beta{"cell", "angle_beta", "degrees", {0.0, 180.0}, detail::kCellAngleBeta, {}};
inline const ParameterSpec cell_angle_gamma{"cell", "angle_gamma", "degrees", {0.0, 180.0}, detail::kCellAngleGamma, {}};

inline const ParameterSpec atom_site_fract_x{"atom_site", "fract_x", "dimensionless", detail::kUnbounded, detail::kFractX, {}};
inline const ParameterSpec atom_site_fract_y{"atom_site", "fract_y", "dimensionless", detail::kUnbounded, detail::kFractY, {}};
inline const ParameterSpec atom_site_fract_z{"atom_site", "fract_z", "dimensionless", detail::kUnbounded, detail::kFractZ, {}};
inline const ParameterSpec atom_site_occupancy{"atom_site", "occupancy", "dimensionless", {0.0, 1.0}, detail::kOccupancy, {}};
// The value is in the site's declared type: B for Biso, U for Uiso, and an anisotropic site's
// equivalent isotropic value (U_eq for Uani, B_eq for Bani and beta).
inline const ParameterSpec atom_site_adp_iso{"atom_site", "adp_iso", "angstrom_squared", {0.0, 10.0}, detail::kAdpIso, detail::kAdpIsoCif};
// An anisotropic site's tensor components, in its declared type: U (Uani) or B (Bani) in A^2, or
// the dimensionless beta.
inline const ParameterSpec atom_site_aniso_adp_11{"atom_site_aniso", "adp_11", "angstrom_squared", {0.0, detail::kInf}, detail::kAdp11, {}};
inline const ParameterSpec atom_site_aniso_adp_22{"atom_site_aniso", "adp_22", "angstrom_squared", {0.0, detail::kInf}, detail::kAdp22, {}};
inline const ParameterSpec atom_site_aniso_adp_33{"atom_site_aniso", "adp_33", "angstrom_squared", {0.0, detail::kInf}, detail::kAdp33, {}};
inline const ParameterSpec atom_site_aniso_adp_12{"atom_site_aniso", "adp_12", "angstrom_squared", detail::kUnbounded, detail::kAdp12, {}};
inline const ParameterSpec atom_site_aniso_adp_13{"atom_site_aniso", "adp_13", "angstrom_squared", detail::kUnbounded, detail::kAdp13, {}};
inline const ParameterSpec atom_site_aniso_adp_23{"atom_site_aniso", "adp_23", "angstrom_squared", detail::kUnbounded, detail::kAdp23, {}};
// A magnetic site's moment components, in Bohr magnetons along the cell axes.
// The largest measured ordered moments (Dy and Ho) are about 10–10.6 μB.
inline const ParameterSpec atom_site_moment_crystalaxis_x{"atom_site_moment", "crystalaxis_x", "bohr_magnetons", {-12.0, 12.0}, detail::kMomentX, detail::kMomentX};
inline const ParameterSpec atom_site_moment_crystalaxis_y{"atom_site_moment", "crystalaxis_y", "bohr_magnetons", {-12.0, 12.0}, detail::kMomentY, detail::kMomentY};
inline const ParameterSpec atom_site_moment_crystalaxis_z{"atom_site_moment", "crystalaxis_z", "bohr_magnetons", {-12.0, 12.0}, detail::kMomentZ, detail::kMomentZ};
// A moment fitted in spherical form: its modulus in Bohr magnetons, its polar angle from +z and its azimuth, in
// degrees. The components then follow from them (crysta writes them as `.`).
inline const ParameterSpec atom_site_moment_spherical_modulus{"atom_site_moment", "spherical_modulus", "bohr_magnetons", {0.0, detail::kInf}, detail::kMomentModulus, detail::kMomentModulus};
inline const ParameterSpec atom_site_moment_spherical_polar{"atom_site_moment", "spherical_polar", "degrees", {0.0, 180.0}, detail::kMomentPolar, detail::kMomentPolar};
inline const ParameterSpec atom_site_moment_spherical_azimuthal{"atom_site_moment", "spherical_azimuthal", "degrees", detail::kUnbounded, detail::kMomentAzimuthal, detail::kMomentAzimuthal};
// An atom type's magnetic form-factor coefficients C2, C4, C6.
inline const ParameterSpec magnetic_form_factor_j2_coefficient{"magnetic_form_factor", "j2_coefficient", "none", detail::kUnbounded, detail::kFormFactorJ2, detail::kFormFactorJ2Cif};
inline const ParameterSpec magnetic_form_factor_j4_coefficient{"magnetic_form_factor", "j4_coefficient", "none", detail::kUnbounded, detail::kFormFactorJ4, detail::kFormFactorJ4Cif};
inline const ParameterSpec magnetic_form_factor_j6_coefficient{"magnetic_form_factor", "j6_coefficient", "none", detail::kUnbounded, detail::kFormFactorJ6, detail::kFormFactorJ6Cif};
// A symmetry-mode amplitude (ISODISTORT's As): in Å for a displacive mode, dimensionless for an occupancy or
// strain mode. Bounded as crysta's dictionary bounds it, which refuses a larger one.
inline const ParameterSpec iso_magneticmode_value{"iso_magneticmode", "value", "bohr_magnetons", detail::kUnbounded, detail::kMagneticMode, {}};
inline const ParameterSpec iso_displacivemode_value{"iso_displacivemode", "value", "angstroms", detail::kUnbounded, detail::kDisplaciveMode, {}};
inline const ParameterSpec iso_occupancymode_value{"iso_occupancymode", "value", "none", detail::kUnbounded, detail::kOccupancyMode, {}};
inline const ParameterSpec iso_strainmode_value{"iso_strainmode", "value", "none", detail::kUnbounded, detail::kStrainMode, {}};

inline const ParameterSpec peak_rise_alpha_0{"instrument_profile", "rise_alpha_0", "microseconds", detail::kUnbounded, detail::kRiseAlpha0, detail::kRiseAlpha0Cif};
inline const ParameterSpec peak_rise_alpha_1{"instrument_profile", "rise_alpha_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kRiseAlpha1, detail::kRiseAlpha1Cif};
inline const ParameterSpec peak_decay_beta_0{"instrument_profile", "decay_beta_0", "microseconds", detail::kUnbounded, detail::kDecayBeta0, detail::kDecayBeta0Cif};
inline const ParameterSpec peak_decay_beta_1{"instrument_profile", "decay_beta_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kDecayBeta1, detail::kDecayBeta1Cif};
inline const ParameterSpec peak_broad_gauss_sigma_0{"instrument_profile", "broad_gauss_sigma_0", "microseconds_squared", detail::kUnbounded, detail::kGaussSigma0, detail::kGaussSigma0Cif};
inline const ParameterSpec peak_broad_gauss_sigma_1{"instrument_profile", "broad_gauss_sigma_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kGaussSigma1, detail::kGaussSigma1Cif};
inline const ParameterSpec peak_broad_gauss_sigma_2{"instrument_profile", "broad_gauss_sigma_2", "microseconds_squared_per_angstrom_squared", detail::kUnbounded, detail::kGaussSigma2, detail::kGaussSigma2Cif};
inline const ParameterSpec peak_broad_lorentz_gamma_0{"instrument_profile", "broad_lorentz_gamma_0", "microseconds", detail::kUnbounded, detail::kLorentzGamma0, detail::kLorentzGamma0Cif};
inline const ParameterSpec peak_broad_lorentz_gamma_1{"instrument_profile", "broad_lorentz_gamma_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kLorentzGamma1, detail::kLorentzGamma1Cif};
inline const ParameterSpec peak_broad_lorentz_gamma_2{"instrument_profile", "broad_lorentz_gamma_2", "microseconds_squared_per_angstrom_squared", detail::kUnbounded, detail::kLorentzGamma2, detail::kLorentzGamma2Cif};
inline const ParameterSpec peak_storage_kappa{"instrument_profile", "storage_kappa", "millielectronvolts", detail::kUnbounded, detail::kStorageKappa, {}};

inline const ParameterSpec peak_broad_gauss_u{"instrument_profile", "broad_gauss_u", "degrees_squared", detail::kUnbounded, detail::kGaussU, detail::kGaussUCif};
inline const ParameterSpec peak_broad_gauss_v{"instrument_profile", "broad_gauss_v", "degrees_squared", detail::kUnbounded, detail::kGaussV, detail::kGaussVCif};
inline const ParameterSpec peak_broad_gauss_w{"instrument_profile", "broad_gauss_w", "degrees_squared", detail::kUnbounded, detail::kGaussW, detail::kGaussWCif};
inline const ParameterSpec peak_broad_lorentz_x{"instrument_profile", "broad_lorentz_x", "degrees", detail::kUnbounded, detail::kLorentzX, detail::kLorentzXCif};
inline const ParameterSpec peak_broad_lorentz_y{"instrument_profile", "broad_lorentz_y", "degrees", detail::kUnbounded, detail::kLorentzY, detail::kLorentzYCif};
inline const ParameterSpec peak_broad_lorentz_z{"instrument_profile", "broad_lorentz_z", "degrees", detail::kUnbounded, detail::kLorentzZ, detail::kLorentzZCif};

// The pseudo-Voigt mixing eta = eta_0 + eta_1 2theta, 2theta in degrees (FullProf Eta0 and X of
// Npr 5). No diffraction-lib counterpart.
inline const ParameterSpec peak_mixing_eta_0{"peak_profile", "mixing_eta_0", "none", detail::kUnbounded, detail::kMixingEta0, {}};
inline const ParameterSpec peak_mixing_eta_1{"peak_profile", "mixing_eta_1", "none", detail::kUnbounded, detail::kMixingEta1, {}};

// Diffraction-lib's FcjAsymmetryMixin and BerarBaldinozziAsymmetryMixin, verbatim.
inline const ParameterSpec peak_asym_fcj_1{"instrument_profile", "asym_fcj_sl", "none", detail::kUnbounded, detail::kAsymFcj1, detail::kAsymFcj1Cif};
inline const ParameterSpec peak_asym_fcj_2{"instrument_profile", "asym_fcj_dl", "none", detail::kUnbounded, detail::kAsymFcj2, detail::kAsymFcj2Cif};
inline const ParameterSpec peak_asym_beba_a0{"instrument_profile", "asym_bb_a0", "none", detail::kUnbounded, detail::kAsymBebaA0, detail::kAsymBebaA0Cif};
inline const ParameterSpec peak_asym_beba_b0{"instrument_profile", "asym_bb_b0", "none", detail::kUnbounded, detail::kAsymBebaB0, detail::kAsymBebaB0Cif};
inline const ParameterSpec peak_asym_beba_a1{"instrument_profile", "asym_bb_a1", "none", detail::kUnbounded, detail::kAsymBebaA1, detail::kAsymBebaA1Cif};
inline const ParameterSpec peak_asym_beba_b1{"instrument_profile", "asym_bb_b1", "none", detail::kUnbounded, detail::kAsymBebaB1, detail::kAsymBebaB1Cif};

// FullProf's AsyLim — reflections at or above it get no Berar-Baldinozzi correction; default
// 180. No diffraction-lib counterpart (register row D62).
inline const ParameterSpec peak_asym_beba_limit{"instrument_profile", "asym_bb_limit", "degrees", ParameterRange{0.0, 180.0}, detail::kAsymBebaLimit, {}};

inline const ParameterSpec instrument_d_to_tof_offset{"instrument", "calib_d_to_tof_offset", "microseconds", detail::kUnbounded, detail::kDtofOffset, detail::kDtofOffsetCif};
inline const ParameterSpec instrument_d_to_tof_linear{"instrument", "calib_d_to_tof_linear", "microseconds_per_angstrom", detail::kUnbounded, detail::kDtofLinear, detail::kDtofLinearCif};
inline const ParameterSpec instrument_d_to_tof_quadratic{"instrument", "calib_d_to_tof_quadratic", "microseconds_per_angstrom_squared", detail::kUnbounded, detail::kDtofQuadratic, detail::kDtofQuadraticCif};
// The fourth TOF calibration term, TOF = ... + reciprocal/d. diffraction-lib's TofPdInstrument
// carries it and crysta names it, so edi-py must too (crysta-py ⊆ edi-py); until now edi accepted
// the tag on read and dropped it on rewrite (deviation register D15).
inline const ParameterSpec instrument_d_to_tof_reciprocal{"instrument", "calib_d_to_tof_reciprocal", "microsecond_angstroms", detail::kUnbounded, detail::kDtofReciprocal, detail::kDtofReciprocalCif};
inline const ParameterSpec instrument_wavelength{"instrument", "setup_wavelength", "angstroms", {0.0, detail::kInf}, detail::kWavelength, detail::kWavelengthCif};
inline const ParameterSpec instrument_twotheta_bank{"instrument", "setup_twotheta_bank", "degrees", detail::kUnbounded, detail::kTwothetaBank, detail::kTwothetaBankCif};
inline const ParameterSpec instrument_twotheta_offset{"instrument", "calib_twotheta_offset", "degrees", detail::kUnbounded, detail::kTwothetaOffset, detail::kTwothetaOffsetCif};
// The CW line shifts FullProf calls SyCos and SySin, each added to every reflection's centre as
// coefficient * cos(2theta_B) / sin(2theta_B) (Debye-Scherrer). Upstream
// CwlPdInstrumentBase.calib_sample_displacement / .calib_sample_transparency (tags, units and the
// unbounded range mirrored; crysta dictionary rows instrument.calib_sample_*, family cwl).
inline const ParameterSpec instrument_sample_displacement{"instrument", "calib_sample_displacement", "degrees", detail::kUnbounded, detail::kSampleDisplacement, detail::kSampleDisplacementCif};
inline const ParameterSpec instrument_sample_transparency{"instrument", "calib_sample_transparency", "degrees", detail::kUnbounded, detail::kSampleTransparency, detail::kSampleTransparencyCif};
// The X-ray CW monochromator polarization, P = 1 - K + K cos^2(2theta_m) cos^2(2theta). Upstream
// CwlPdXrayInstrument.setup_polarization_coefficient / .setup_monochromator_twotheta (tags, units, display names
// and the [0, 1] / [0, 180) ranges mirrored, the open end closed as crysta's dictionary rows instrument.setup_*
// are, family cwl, X-ray only). Fit parameters here; upstream holds them fixed.
inline const ParameterSpec instrument_polarization_coefficient{"instrument", "setup_polarization_coefficient", "dimensionless", ParameterRange{0.0, 1.0}, detail::kPolarizationCoefficient, detail::kPolarizationCoefficientCif};
inline const ParameterSpec instrument_monochromator_twotheta{"instrument", "setup_monochromator_twotheta", "degrees", ParameterRange{0.0, 180.0}, detail::kMonochromatorTwotheta, detail::kMonochromatorTwothetaCif};
// The X-ray CW K-alpha doublet: the pattern is the first wavelength's plus the ratio times the second's.
// Upstream CwlInstrumentBase.setup_wavelength_2 / .setup_wavelength_2_to_1_ratio (tags, units, display names
// and the ratio's [0, 1] range mirrored), X-ray only here. Fit parameters here; upstream holds them fixed.
inline const ParameterSpec instrument_wavelength_2{"instrument", "setup_wavelength_2", "angstroms", {0.0, detail::kInf}, detail::kWavelength2, detail::kWavelength2Cif};
inline const ParameterSpec instrument_wavelength_2_to_1_ratio{"instrument", "setup_wavelength_2_to_1_ratio", "dimensionless", ParameterRange{0.0, 1.0}, detail::kWavelengthRatio, detail::kWavelengthRatioCif};

inline const ParameterSpec linked_structure_scale{"linked_structure", "scale", "dimensionless", detail::kUnbounded, detail::kScale, detail::kScaleCif};
// A time-of-flight phase's Sabine powder extinction, ge 0.
inline const ParameterSpec linked_structure_extinction{"linked_structure", "extinction", "dimensionless", {0.0, detail::kInf}, detail::kLinkExtinction, {}};
inline const ParameterSpec background_intensity{"background", "intensity", "arbitrary", detail::kUnbounded, detail::kBackgroundIntensity, detail::kBackgroundIntensityCif};

// A Laue orbit's extracted |F|² in the units of F² calc (crysta's dictionary row
// extracted_intensity.f_squared, ge 0); fitted on a Pawley structure only.
inline const ParameterSpec extracted_intensity_f_squared{"extracted_intensity", "f_squared", "dimensionless", {0.0, detail::kInf}, detail::kExtractedIntensity, detail::kExtractedIntensityCif};
// A time-of-flight special reflection's additions.
inline const ParameterSpec special_reflection_broad_gauss_sigma_0{"special_reflection", "broad_gauss_sigma_0", "microseconds_squared", detail::kUnbounded, detail::kSpecialSigma0, {}};
inline const ParameterSpec special_reflection_broad_lorentz_gamma_0{"special_reflection", "broad_lorentz_gamma_0", "microseconds", detail::kUnbounded, detail::kSpecialGamma0, {}};
inline const ParameterSpec special_reflection_calib_d_to_tof_offset{"special_reflection", "calib_d_to_tof_offset", "microseconds", detail::kUnbounded, detail::kSpecialOffset, {}};

// A polynomial or Chebyshev background term's coefficient (diffraction-lib
// `PolynomialTerm.coef`).
inline const ParameterSpec background_coef{"background", "coef", "arbitrary", detail::kUnbounded, detail::kBackgroundCoef, detail::kBackgroundCoefCif};

// edi-only (no upstream counterpart — diffraction-lib has no TOF absorption category).
inline const ParameterSpec absorption_abscor1{"absorption", "abscor1", "reciprocal_angstroms", detail::kUnbounded, detail::kAbscor1, {}};
// The CW cylinder body — upstream CylinderHewatAbsorption.mu_r (diffraction-lib tags and
// ge-0 range mirrored; crysta dictionary row absorption.mu_r, family cwl).
inline const ParameterSpec absorption_mu_r{"absorption", "mu_r", "dimensionless", {0.0, detail::kInf}, detail::kMuR, detail::kMuRCif};
// The surface roughness of a flat specimen in reflection, two parameters per model. A fit may leave a model's range,
// which crysta reports, so no value is refused here.
inline const ParameterSpec surface_roughness_suortti_a{"surface_roughness", "suortti_a", "dimensionless", detail::kUnbounded, detail::kRoughness0, detail::kRoughness0Cif};
inline const ParameterSpec surface_roughness_suortti_b{"surface_roughness", "suortti_b", "dimensionless", detail::kUnbounded, detail::kRoughness1, detail::kRoughness1Cif};
inline const ParameterSpec surface_roughness_pitschke_a{"surface_roughness", "pitschke_a", "dimensionless", detail::kUnbounded, detail::kRoughness2, detail::kRoughness2Cif};
inline const ParameterSpec surface_roughness_pitschke_b{"surface_roughness", "pitschke_b", "dimensionless", detail::kUnbounded, detail::kRoughness3, detail::kRoughness3Cif};
// A single crystal's isotropic Becker-Coppens extinction (edi ADR-0049): the domain radius r in micrometres and the
// mosaic spread g in inverse radians, the inverse width of the mosaic distribution (larger is narrower), a plain
// number like any other.
inline const ParameterSpec extinction_domain_radius{"extinction", "domain_radius", "micrometres", {0.0, detail::kInf}, detail::kExtinctionDomainRadius, detail::kExtinctionDomainRadiusCif};
inline const ParameterSpec extinction_mosaic_spread{"extinction", "mosaic_spread", "reciprocal_radians", {0.0, detail::kInf}, detail::kExtinctionMosaicSpread, detail::kExtinctionMosaicSpreadCif};
// The crystal taken as a sphere, in millimetres as `_exptl_crystal.size_rad`: each reflection's mean path through it.
inline const ParameterSpec extinction_crystal_radius{"extinction", "crystal_radius", "millimetres", {0.0, detail::kInf}, detail::kExtinctionCrystalRadius, detail::kExtinctionCrystalRadiusCif};
// Larson's empirical extinction coefficient x, SHELXL's EXTI: F² calc is multiplied by [1 + 0.001 x F² λ³ / sin 2θ]^(-1/2).
inline const ParameterSpec extinction_coefficient{"extinction", "coefficient", "dimensionless", {0.0, detail::kInf}, detail::kExtinctionCoefficient, detail::kExtinctionCoefficientCif};
// Larson's anisotropic tensor (FullProf's model 4; Qureshi, Mag2Pol manual 5.1.3, eq. 3.2): x_aniso =
// x11 h² + x22 k² + x33 l² + x12 hk + x13 hl + x23 kl in place of 4 x (sin θ/λ)².
inline const ParameterSpec extinction_coefficient_11{"extinction", "coefficient_11", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient11, detail::kExtinctionCoefficient11Cif};
inline const ParameterSpec extinction_coefficient_22{"extinction", "coefficient_22", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient22, detail::kExtinctionCoefficient22Cif};
inline const ParameterSpec extinction_coefficient_33{"extinction", "coefficient_33", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient33, detail::kExtinctionCoefficient33Cif};
inline const ParameterSpec extinction_coefficient_12{"extinction", "coefficient_12", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient12, detail::kExtinctionCoefficient12Cif};
inline const ParameterSpec extinction_coefficient_13{"extinction", "coefficient_13", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient13, detail::kExtinctionCoefficient13Cif};
inline const ParameterSpec extinction_coefficient_23{"extinction", "coefficient_23", "dimensionless", detail::kUnbounded, detail::kExtinctionCoefficient23, detail::kExtinctionCoefficient23Cif};
// Upstream PrefOrient.march_r / .march_random_fract (diffraction-lib tags; crysta dictionary
// rows preferred_orientation.*, family cwl, ADR-0068). march_r is strictly positive — the loader
// and the setters refuse 0, which a closed range cannot say.
inline const ParameterSpec preferred_orientation_march_r{"preferred_orientation", "march_r", "dimensionless", {0.0, detail::kInf}, detail::kMarchR, detail::kMarchRCif};
inline const ParameterSpec preferred_orientation_march_random_fract{"preferred_orientation", "march_random_fract", "dimensionless", {0.0, 1.0}, detail::kMarchRandomFract, detail::kMarchRandomFractCif};
// ADR-0129: a structure's crystallite lengths (nm) and orientation angles (degrees), the
// size-distribution parameter tau (its upper bound depends on the shape, which crysta checks) and
// the size and strain Lorentzian fractions; and the value of a size or strain coefficient.
inline const ParameterSpec sample_broadening_length_1{"microstructure_shape", "length_1", "nanometres", {0.0, detail::kInf}, detail::kSampleBroadeningLength1, {}};
inline const ParameterSpec sample_broadening_length_2{"microstructure_shape", "length_2", "nanometres", {0.0, detail::kInf}, detail::kSampleBroadeningLength2, {}};
inline const ParameterSpec sample_broadening_length_3{"microstructure_shape", "length_3", "nanometres", {0.0, detail::kInf}, detail::kSampleBroadeningLength3, {}};
inline const ParameterSpec sample_broadening_angle_1{"microstructure_shape", "angle_1", "degrees", detail::kUnbounded, detail::kSampleBroadeningAngle1, {}};
inline const ParameterSpec sample_broadening_angle_2{"microstructure_shape", "angle_2", "degrees", detail::kUnbounded, detail::kSampleBroadeningAngle2, {}};
inline const ParameterSpec sample_broadening_angle_3{"microstructure_shape", "angle_3", "degrees", detail::kUnbounded, detail::kSampleBroadeningAngle3, {}};
inline const ParameterSpec sample_broadening_size_tau{"microstructure_shape", "size_tau", "dimensionless", {1.0, detail::kInf}, detail::kSampleBroadeningSizeTau, {}};
inline const ParameterSpec sample_broadening_size_mixing{"microstructure", "size_mixing", "dimensionless", {0.0, 1.0}, detail::kSampleBroadeningSizeMixing, {}};
inline const ParameterSpec sample_broadening_strain_mixing{"microstructure", "strain_mixing", "dimensionless", {0.0, 1.0}, detail::kSampleBroadeningStrainMixing, {}};
inline const ParameterSpec sample_broadening_broad_gauss_size{"microstructure", "size_gauss", "microseconds_squared_per_angstrom_squared", detail::kUnbounded, detail::kSampleBroadeningGaussSize, {}};
inline const ParameterSpec sample_broadening_broad_gauss_strain{"microstructure", "strain_gauss", "microseconds_per_angstrom", detail::kUnbounded, detail::kSampleBroadeningGaussStrain, {}};
inline const ParameterSpec sample_broadening_broad_lorentz_size{"microstructure", "size_lorentz", "microseconds_squared_per_angstrom_squared", detail::kUnbounded, detail::kSampleBroadeningLorentzSize, {}};
inline const ParameterSpec sample_broadening_broad_lorentz_strain{"microstructure", "strain_lorentz", "microseconds_per_angstrom", detail::kUnbounded, detail::kSampleBroadeningLorentzStrain, {}};
inline const ParameterSpec size_coefficient_value{"microstructure_size_coefficient", "value", "dimensionless", detail::kUnbounded, detail::kSizeCoefficientValue, {}};
inline const ParameterSpec strain_coefficient_value{"microstructure_strain_coefficient", "value", "dimensionless", detail::kUnbounded, detail::kStrainCoefficientValue, {}};

// ADR-0129: the instrument resolution items.
inline const ParameterSpec peak_correction_rise_alpha_0{"peak_correction", "rise_alpha_0", "none", detail::kUnbounded, detail::kResPeakCorrectionRiseAlpha0, detail::kResPeakCorrectionRiseAlpha0Cif};
inline const ParameterSpec peak_correction_rise_alpha_1{"peak_correction", "rise_alpha_1", "none", detail::kUnbounded, detail::kResPeakCorrectionRiseAlpha1, detail::kResPeakCorrectionRiseAlpha1Cif};
inline const ParameterSpec peak_correction_decay_beta_0{"peak_correction", "decay_beta_0", "none", detail::kUnbounded, detail::kResPeakCorrectionDecayBeta0, detail::kResPeakCorrectionDecayBeta0Cif};
inline const ParameterSpec peak_correction_decay_beta_1{"peak_correction", "decay_beta_1", "none", detail::kUnbounded, detail::kResPeakCorrectionDecayBeta1, detail::kResPeakCorrectionDecayBeta1Cif};
inline const ParameterSpec peak_correction_broad_gauss_sigma_0{"peak_correction", "broad_gauss_sigma_0", "microseconds_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussSigma0, detail::kResPeakCorrectionBroadGaussSigma0Cif};
inline const ParameterSpec peak_correction_broad_gauss_sigma_1{"peak_correction", "broad_gauss_sigma_1", "microseconds_squared_per_angstrom_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussSigma1, detail::kResPeakCorrectionBroadGaussSigma1Cif};
inline const ParameterSpec peak_correction_broad_gauss_sigma_2{"peak_correction", "broad_gauss_sigma_2", "none", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussSigma2, detail::kResPeakCorrectionBroadGaussSigma2Cif};
inline const ParameterSpec peak_correction_broad_lorentz_gamma_0{"peak_correction", "broad_lorentz_gamma_0", "microseconds", detail::kUnbounded, detail::kResPeakCorrectionBroadLorentzGamma0, detail::kResPeakCorrectionBroadLorentzGamma0Cif};
inline const ParameterSpec peak_correction_broad_lorentz_gamma_1{"peak_correction", "broad_lorentz_gamma_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kResPeakCorrectionBroadLorentzGamma1, detail::kResPeakCorrectionBroadLorentzGamma1Cif};
inline const ParameterSpec peak_correction_broad_lorentz_gamma_2{"peak_correction", "broad_lorentz_gamma_2", "microseconds_per_angstrom_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadLorentzGamma2, detail::kResPeakCorrectionBroadLorentzGamma2Cif};
inline const ParameterSpec peak_correction_broad_gauss_u{"peak_correction", "broad_gauss_u", "degrees_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussU, detail::kResPeakCorrectionBroadGaussUCif};
inline const ParameterSpec peak_correction_broad_gauss_v{"peak_correction", "broad_gauss_v", "degrees_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussV, detail::kResPeakCorrectionBroadGaussVCif};
inline const ParameterSpec peak_correction_broad_gauss_w{"peak_correction", "broad_gauss_w", "degrees_squared", detail::kUnbounded, detail::kResPeakCorrectionBroadGaussW, detail::kResPeakCorrectionBroadGaussWCif};
inline const ParameterSpec peak_correction_broad_lorentz_x{"peak_correction", "broad_lorentz_x", "degrees", detail::kUnbounded, detail::kResPeakCorrectionBroadLorentzX, detail::kResPeakCorrectionBroadLorentzXCif};
inline const ParameterSpec peak_correction_broad_lorentz_y{"peak_correction", "broad_lorentz_y", "degrees", detail::kUnbounded, detail::kResPeakCorrectionBroadLorentzY, detail::kResPeakCorrectionBroadLorentzYCif};
inline const ParameterSpec instrument_correction_calib_d_to_tof_linear{"instrument_correction", "calib_d_to_tof_linear", "microseconds_per_angstrom", detail::kUnbounded, detail::kResInstrumentCorrectionCalibDToTofLinear, detail::kResInstrumentCorrectionCalibDToTofLinearCif};
inline const ParameterSpec instrument_correction_calib_d_to_tof_quadratic{"instrument_correction", "calib_d_to_tof_quadratic", "microseconds_per_angstrom_squared", detail::kUnbounded, detail::kResInstrumentCorrectionCalibDToTofQuadratic, detail::kResInstrumentCorrectionCalibDToTofQuadraticCif};
inline const ParameterSpec instrument_calib_d_to_tof_thermal_offset{"instrument", "calib_d_to_tof_thermal_offset", "microseconds", detail::kUnbounded, detail::kResInstrumentCalibDToTofThermalOffset, detail::kResInstrumentCalibDToTofThermalOffsetCif};
inline const ParameterSpec instrument_calib_d_to_tof_thermal_linear{"instrument", "calib_d_to_tof_thermal_linear", "microseconds_per_angstrom", detail::kUnbounded, detail::kResInstrumentCalibDToTofThermalLinear, detail::kResInstrumentCalibDToTofThermalLinearCif};
inline const ParameterSpec instrument_calib_d_to_tof_thermal_reciprocal{"instrument", "calib_d_to_tof_thermal_reciprocal", "microsecond_angstroms", detail::kUnbounded, detail::kResInstrumentCalibDToTofThermalReciprocal, detail::kResInstrumentCalibDToTofThermalReciprocalCif};
inline const ParameterSpec instrument_calib_crossover_position{"instrument", "calib_crossover_position", "reciprocal_angstroms", detail::kUnbounded, detail::kResInstrumentCalibCrossoverPosition, detail::kResInstrumentCalibCrossoverPositionCif};
inline const ParameterSpec instrument_calib_crossover_width{"instrument", "calib_crossover_width", "angstroms", detail::kUnbounded, detail::kResInstrumentCalibCrossoverWidth, detail::kResInstrumentCalibCrossoverWidthCif};
inline const ParameterSpec peak_rise_time_epithermal_0{"instrument_profile", "rise_time_epithermal_0", "microseconds", detail::kUnbounded, detail::kResPeakRiseEpithermal0, detail::kResPeakRiseEpithermal0Cif};
inline const ParameterSpec peak_decay_time_epithermal_0{"instrument_profile", "decay_time_epithermal_0", "microseconds", detail::kUnbounded, detail::kResPeakDecayEpithermal0, detail::kResPeakDecayEpithermal0Cif};
inline const ParameterSpec peak_rise_time_epithermal_1{"instrument_profile", "rise_time_epithermal_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kResPeakRiseEpithermal1, detail::kResPeakRiseEpithermal1Cif};
inline const ParameterSpec peak_decay_time_epithermal_1{"instrument_profile", "decay_time_epithermal_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kResPeakDecayEpithermal1, detail::kResPeakDecayEpithermal1Cif};
inline const ParameterSpec peak_rise_time_thermal_0{"instrument_profile", "rise_time_thermal_0", "microseconds", detail::kUnbounded, detail::kResPeakRiseThermal0, detail::kResPeakRiseThermal0Cif};
inline const ParameterSpec peak_decay_time_thermal_0{"instrument_profile", "decay_time_thermal_0", "microseconds", detail::kUnbounded, detail::kResPeakDecayThermal0, detail::kResPeakDecayThermal0Cif};
inline const ParameterSpec peak_rise_time_thermal_1{"instrument_profile", "rise_time_thermal_1", "microsecond_angstroms", detail::kUnbounded, detail::kResPeakRiseThermal1, detail::kResPeakRiseThermal1Cif};
inline const ParameterSpec peak_decay_time_thermal_1{"instrument_profile", "decay_time_thermal_1", "microsecond_angstroms", detail::kUnbounded, detail::kResPeakDecayThermal1, detail::kResPeakDecayThermal1Cif};
inline const ParameterSpec instrument_correction_calib_d_to_tof_thermal_offset{"instrument_correction", "calib_d_to_tof_thermal_offset", "microseconds", detail::kUnbounded, detail::kResInstrumentCorrectionCalibDToTofThermalOffset, detail::kResInstrumentCorrectionCalibDToTofThermalOffsetCif};
inline const ParameterSpec instrument_correction_calib_d_to_tof_thermal_linear{"instrument_correction", "calib_d_to_tof_thermal_linear", "microseconds_per_angstrom", detail::kUnbounded, detail::kResInstrumentCorrectionCalibDToTofThermalLinear, detail::kResInstrumentCorrectionCalibDToTofThermalLinearCif};
inline const ParameterSpec instrument_correction_calib_d_to_tof_thermal_reciprocal{"instrument_correction", "calib_d_to_tof_thermal_reciprocal", "microsecond_angstroms", detail::kUnbounded, detail::kResInstrumentCorrectionCalibDToTofThermalReciprocal, detail::kResInstrumentCorrectionCalibDToTofThermalReciprocalCif};
inline const ParameterSpec instrument_correction_calib_crossover_position{"instrument_correction", "calib_crossover_position", "reciprocal_angstroms", detail::kUnbounded, detail::kResInstrumentCorrectionCalibCrossoverPosition, detail::kResInstrumentCorrectionCalibCrossoverPositionCif};
inline const ParameterSpec instrument_correction_calib_crossover_width{"instrument_correction", "calib_crossover_width", "angstroms", detail::kUnbounded, detail::kResInstrumentCorrectionCalibCrossoverWidth, detail::kResInstrumentCorrectionCalibCrossoverWidthCif};
inline const ParameterSpec peak_correction_rise_time_epithermal_0{"peak_correction", "rise_time_epithermal_0", "microseconds", detail::kUnbounded, detail::kResPeakCorrectionRiseEpithermal0, detail::kResPeakCorrectionRiseEpithermal0Cif};
inline const ParameterSpec peak_correction_decay_time_epithermal_0{"peak_correction", "decay_time_epithermal_0", "microseconds", detail::kUnbounded, detail::kResPeakCorrectionDecayEpithermal0, detail::kResPeakCorrectionDecayEpithermal0Cif};
inline const ParameterSpec peak_correction_rise_time_epithermal_1{"peak_correction", "rise_time_epithermal_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kResPeakCorrectionRiseEpithermal1, detail::kResPeakCorrectionRiseEpithermal1Cif};
inline const ParameterSpec peak_correction_decay_time_epithermal_1{"peak_correction", "decay_time_epithermal_1", "microseconds_per_angstrom", detail::kUnbounded, detail::kResPeakCorrectionDecayEpithermal1, detail::kResPeakCorrectionDecayEpithermal1Cif};
inline const ParameterSpec peak_correction_rise_time_thermal_0{"peak_correction", "rise_time_thermal_0", "microseconds", detail::kUnbounded, detail::kResPeakCorrectionRiseThermal0, detail::kResPeakCorrectionRiseThermal0Cif};
inline const ParameterSpec peak_correction_decay_time_thermal_0{"peak_correction", "decay_time_thermal_0", "microseconds", detail::kUnbounded, detail::kResPeakCorrectionDecayThermal0, detail::kResPeakCorrectionDecayThermal0Cif};
inline const ParameterSpec peak_correction_rise_time_thermal_1{"peak_correction", "rise_time_thermal_1", "microsecond_angstroms", detail::kUnbounded, detail::kResPeakCorrectionRiseThermal1, detail::kResPeakCorrectionRiseThermal1Cif};
inline const ParameterSpec peak_correction_decay_time_thermal_1{"peak_correction", "decay_time_thermal_1", "microsecond_angstroms", detail::kUnbounded, detail::kResPeakCorrectionDecayThermal1, detail::kResPeakCorrectionDecayThermal1Cif};
}  // namespace spec

// Unbounded amplitudes accept any finite coefficient.
inline void check_finite_mode_amplitude(const ParameterSpec* spec, double value) {
    const std::string_view category = spec != nullptr ? spec->category : "";
    if (!std::isfinite(value) && category.starts_with("iso_") && category.ends_with("mode")) {
        throw std::invalid_argument("A mode amplitude must be finite");
    }
}

// The admissible-range rule of the Python attribute boundary (`lib/src/bindings.cpp`
// `check_range`), in the core so the app applies the same rule with the same message; the binding
// keeps its own copy unchanged (owner, 2026-09-27), held equal by a parity test.
inline void check_admissible(const ParameterSpec* spec, double value, const char* where) {
    check_finite_mode_amplitude(spec, value);
    if (spec != nullptr && (value < spec->range.min || value > spec->range.max)) {
        throw std::invalid_argument(std::string(where) + " value " + std::format("{:f}", value) +
                                    " is outside the declared admissible range [" +
                                    std::format("{:f}", spec->range.min) + ", " +
                                    std::format("{:f}", spec->range.max) + "]");
    }
}

namespace detail {
class MomentComponentRangeError : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};
}  // namespace detail

// Moment components have a physical limit on derived and fitted values as well as manual edits.
inline void check_moment_component(const ParameterSpec* spec, double value) {
    if (spec == &spec::atom_site_moment_crystalaxis_x || spec == &spec::atom_site_moment_crystalaxis_y ||
        spec == &spec::atom_site_moment_crystalaxis_z) {
        try {
            check_admissible(spec, value, spec->name);
        } catch (const std::invalid_argument& error) {
            throw detail::MomentComponentRangeError(error.what());
        }
    }
}

// A value inside its range that a user may still not enter. A wavelength is above 0, which a closed range cannot say;
// the second wavelength is 0 where there is none, so it stays allowed.
inline void check_enterable(const ParameterSpec* spec, double value) {
    if (spec == &spec::instrument_wavelength && !(std::isfinite(value) && value > 0.0)) {
        throw std::invalid_argument("A wavelength must be above 0 Å");
    }
}

}  // namespace edi

#endif  // EDI_PARAMETER_SPEC_HPP
