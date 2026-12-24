"""The authored ASCII observations and their expected scan-reader uncertainties."""


def scan_rows(path):
    rows = []
    for line in path.read_text().splitlines():
        try:
            columns = tuple(map(float, line.split()))
        except ValueError:
            continue
        if len(columns) == 3:
            x, y, sigma = columns
            rows.append((round(x, 4), y, sigma))
    return scan_uncertainties(rows)


def scan_uncertainties(rows):
    weighted = any(sigma > 0 for _, _, sigma in rows)
    return [
        (x, y, sigma if sigma >= 0.0001 or (weighted and sigma == 0) else 1.0)
        for x, y, sigma in rows
    ]
