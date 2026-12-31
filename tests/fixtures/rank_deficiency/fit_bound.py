"""How far a correct fit may end from a stored one.

A fit stops once chi-square changes by less than 1e-4 relative, so two correct fits seldom end at
the same digits. Near the minimum a relative rise r of chi-square moves the parameters by up to
sqrt(r * (points - free)) standard uncertainties.
"""

STOP_RULE = 1e-4  # relative change of chi-square at which a fit stops
CHI_SQUARE_RISE = 1e-6  # relative; a chosen margin, six times the largest rise measured
VALUE_MOVE = 0.1  # in the stored uncertainty; what the rise above allows for most of these fits
UNCERTAINTY_CHANGE = 0.01  # relative; a chosen margin

# For a fit whose end depends on its start. The 2 % is more than the 1.3 % between the ends of
# seven starts, the 10 % five times the largest change between the two recorded ends.
OPEN_CHI_SQUARE_FALL = 0.02
OPEN_UNCERTAINTY_CHANGE = 0.1


def departures(stored, observed):
    """Name each quantity of `observed` that ends further from `stored` than a correct fit may."""
    found = []
    chi, end = (float(row['reduced_chi_square']) for row in (stored, observed))
    # A much lower chi-square with the same values means that something else is fitted.
    if not chi * (1 - STOP_RULE) <= end <= chi * (1 + CHI_SQUARE_RISE):
        found.append('reduced_chi_square')
    for name in stored:
        if not name.endswith('.value'):
            continue
        error = name.removesuffix('value') + 'uncertainty'
        value, su = float(stored[name]), float(stored[error])
        if not abs(float(observed[name]) - value) <= VALUE_MOVE * su:
            found.append(name)
        if not abs(float(observed[error]) - su) <= UNCERTAINTY_CHANGE * su:
            found.append(error)
    return found


def open_end_departures(stored, observed, loose):
    """The same for a fit whose end depends on its start; `loose` names what is not held."""
    found = []
    chi, end = (float(row['reduced_chi_square']) for row in (stored, observed))
    if not chi * (1 - OPEN_CHI_SQUARE_FALL) <= end <= chi * (1 + STOP_RULE):
        found.append('reduced_chi_square')
    for name in stored:
        path = name.removesuffix('.value')
        if path == name or path in loose:
            continue
        error = path + '.uncertainty'
        su = float(stored[error])
        if not abs(float(observed[name]) - float(stored[name])) <= su:
            found.append(name)
        if not abs(float(observed[error]) - su) <= OPEN_UNCERTAINTY_CHANGE * su:
            found.append(error)
    return found
