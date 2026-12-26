// The Examples page's fit-method filter: hides the rows of the other methods, and a section with no row left.
document.addEventListener("DOMContentLoaded", () => {
  const select = document.querySelector("select[data-example-filter]");
  if (!select) return;
  const tables = [...document.querySelectorAll(".md-content table")].filter((table) => table.querySelector(".ed-tag"));
  const heading = (table) => {
    let node = table;
    while (node && node.tagName !== "H2") node = node.previousElementSibling || node.parentElement;
    return node;
  };
  const update = () => {
    for (const table of tables) {
      let shown = false;
      for (const row of table.tBodies[0].rows) {
        const chips = [...row.querySelectorAll(`[data-ed-tag="${select.dataset.exampleFilter}"]`)];
        row.hidden = Boolean(select.value) && !chips.some((chip) => chip.dataset.edToken === select.value);
        shown ||= !row.hidden;
      }
      table.tHead.hidden = !shown;
      table.classList.toggle("ed-no-rows", !shown);
      const title = heading(table);
      if (title) title.hidden = !shown;
    }
  };
  select.addEventListener("change", update);
  update();
});
