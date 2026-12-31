"""What may follow a first fit of Auto fit that was kept (ADR-0171)."""

SECOND_WAY = (
    'structure.scale',
    'first_fit',
)  # from the start: the scales, then all that is ticked


def check_what_follows(report):
    """No group follows a good first fit. It is made in two ways, and the lower end is kept."""
    rows = [row for row in report['stages'] if row['name'] != 'weak_terms']
    # At the very end a value no specimen has is held at its limit, and the rest is fitted again.
    limits = [row for row in rows if row['name'] == 'physical_values']
    rows = rows[: len(rows) - len(limits)]
    told = {row['path'] for row in report['held'] if 'chi_square_fitted' in row}
    for row in limits:
        assert row['retry_removed'], 'That step is made only for a value held at its limit'
        assert row['status'] == 'undone' or set(row['retry_removed']) <= told, (
            'The report says what the fit gave for each value held there'
        )
    first, *second = rows
    assert first['name'] == 'first_fit', 'What is marked is fitted at once before anything else'
    names = tuple(row['name'] for row in second)
    assert names in {(), SECOND_WAY}, 'Only the second way follows the first'
    fits = [row for row in rows if row['name'] == 'first_fit']
    kept = [row for row in fits if row['status'] in {'accepted', 'reduced'}]
    assert len(kept) == 1, 'One of the two ways is kept'
    if second:
        assert second[1]['part'] == 2, 'The row says that it is the second way'
        ends = [row['chi_square_after'] for row in fits if row['chi_square_after'] is not None]
        # Ends that are the same within the precision of a fit keep the first way. An end with more
        # terms has to be lower by F = 4 for each of them.
        free = [len(row['tried']) - len(row['retry_removed']) for row in fits]
        more = max(free[1] - free[0], 0) if kept[0] is fits[0] else 0
        worth = 4 * more / (report['n_points'] - report['n_free'])
        assert kept[0]['chi_square_after'] <= min(ends) * (1 + 1e-4 + worth), (
            'The lower end is kept'
        )
    # A run that ends unphysical gives that as its reason.
    assert report['status'] != 'completed' or report['reason'] == 'first_fit', (
        'The first fit is the result'
    )
