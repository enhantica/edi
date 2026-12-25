# CeO₂ size-strain round robin, laboratory X-ray: the sample alone

A test project. It holds the nanocrystalline sample of
[`pd-xray-cwl_ceo2-round-robin`](../pd-xray-cwl_ceo2-round-robin/index.md) without the standard, as a single fit: the
instrument from `data/lemans.irf`, fixed, and the sample's 15 parameters free, its surface roughness among them. The
example explains the model.

## Run it

```bash
python -m edi fit docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project --dry
```

## What is checked

`expected.json` holds the point count and the size of the free set (references), and regression pins of the fit's
iteration count, reduced chi-square, Rwp, the two size terms, the two B iso and the two roughness coefficients
(`tools/checks/cli_projects.py`). They are the values the example's independent fit gives for this experiment.
