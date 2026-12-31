# SPDX-License-Identifier: BSD-3-Clause
"""Draw a ```mermaid block of a page as a diagram.

The theme draws it in the browser and loads the Mermaid library only on a page that has one. The
fence is registered here because in mkdocs.yml it needs a Python tag, and then the file is no plain
YAML any more for the other readers of its menu.
"""

from mkdocs.config.defaults import MkDocsConfig
from pymdownx.superfences import fence_code_format


def on_config(config: MkDocsConfig) -> MkDocsConfig:
    """Register the fence."""
    fences = config['mdx_configs'].setdefault('pymdownx.superfences', {})
    fences.setdefault('custom_fences', []).append({
        'name': 'mermaid',
        'class': 'mermaid',
        'format': fence_code_format,
    })
    return config
