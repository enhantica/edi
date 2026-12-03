"""Check the weighted fit objective on a closed-form example."""

from tests.fixtures.assistant_sequence.oracles import reduced_interval


def test_weighted_objective_uses_declared_relative_and_absolute_weights():
    # The residuals are 1 and 3 sigma, and N minus P is 1.
    banks = [(0.25, 0, [(14, 12, 2)]), (0.75, 0, [(22, 10, 4)])]
    assert reduced_interval(banks, 1) == (2, 7, 7), (
        'Weights 0.25 and 0.75 must produce 7, distinct from both 10 and 14'
    )
