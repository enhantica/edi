# Rietveld fit: PbSO₄, laboratory X-ray

A test project: PbSO₄ fitted to the Rietveld round robin's laboratory X-ray pattern, with the Cu Kα doublet and
Bérar-Baldinozzi asymmetry. The example
[`pd-neut-xray-cwl_pbso4-d1a-lab`](../pd-neut-xray-cwl_pbso4-d1a-lab/index.md) fits the same pattern together with a
neutron one.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_pbso4-lab/project --dry
```

## The start

The project starts the way your own measurement would: zero shift 0, profile terms to one significant figure, Biso 0.5
on every site, coordinates to two decimals, a flat background and the scale to one significant figure.

## What is checked

`expected.json` compares the fit with FullProf's fit of the same pattern from the same start; `PROVENANCE.md` gives the
sources.
