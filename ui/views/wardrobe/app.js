const state = {
  activeScreen: "options",
  enabled: true,
  selectedPlugin: "all",
  search: "",
  variantItems: [],
  plugins: [
    { id: "all", name: "All loaded plugins", type: "ALL" },
    { id: "Skyrim.esm", name: "Skyrim.esm", type: "ESM" },
    { id: "Cloaks&Capes SMP.esp", name: "Cloaks&Capes SMP.esp", type: "ESP" },
    { id: "Vigilant.esm", name: "Vigilant.esm", type: "ESM" },
    { id: "MyArmorPack.esl", name: "MyArmorPack.esl", type: "ESL" }
  ],
  items: [
    { id: "01012345", name: "Cloak of the Imperial Levy", plugin: "Cloaks&Capes SMP.esp", slot: "Cloak" },
    { id: "01012346", name: "College of Winterhold Cloak", plugin: "Cloaks&Capes SMP.esp", slot: "Cloak" },
    { id: "02004411", name: "Ancient Draugr Cloak", plugin: "Vigilant.esm", slot: "Amulet" },
    { id: "02004412", name: "Ami-El's Royal Guard Cloak", plugin: "Vigilant.esm", slot: "Amulet" },
    { id: "00013952", name: "Hide Armor", plugin: "Skyrim.esm", slot: "Body" },
    { id: "fe000801", name: "Royal Elven Dress Cuirass", plugin: "MyArmorPack.esl", slot: "Body" },
    { id: "fe000802", name: "Royal Elven Dress Boots", plugin: "MyArmorPack.esl", slot: "Feet" }
  ]
};

const pluginSelect = document.querySelector("#plugin-select");
const itemSearch = document.querySelector("#item-search");
const itemList = document.querySelector("#item-list");
const variantList = document.querySelector("#variant-list");

function send(channel, payload = {}) {
  window.magelight?.send?.(channel, JSON.stringify(payload));
}

function showScreen(screen) {
  state.activeScreen = screen;
  document.querySelectorAll(".screen").forEach((element) => {
    const active = element.id === `${screen}-screen`;
    element.classList.toggle("active", active);
    element.hidden = !active;
  });
  document.querySelectorAll(".nav-item").forEach((button) => {
    button.classList.toggle("active", button.dataset.screen === screen);
  });
}

function renderPlugins() {
  pluginSelect.replaceChildren(...state.plugins.map((plugin) => {
    const option = document.createElement("option");
    option.value = plugin.id;
    option.textContent = `${plugin.name} (${plugin.type})`;
    option.selected = plugin.id === state.selectedPlugin;
    return option;
  }));
}

function filteredItems() {
  const query = state.search.trim().toLowerCase();
  return state.items.filter((item) =>
    (state.selectedPlugin === "all" || item.plugin === state.selectedPlugin) &&
    (!query || item.name.toLowerCase().includes(query))
  );
}

function renderItems() {
  itemList.replaceChildren(...filteredItems().map((item) => {
    const button = document.createElement("button");
    button.type = "button";
    button.className = "item-row";
    button.setAttribute("role", "option");
    button.title = "Double-click to add to the selected variant";
    button.innerHTML = `<span>${item.name}</span><small>${item.plugin} · ${item.slot}</small>`;
    button.addEventListener("dblclick", () => addToVariant(item));
    return button;
  }));
}

function addToVariant(item) {
  state.variantItems = state.variantItems.filter((variantItem) => variantItem.slot !== item.slot);
  state.variantItems.push(item);
  renderVariants();
  send("wardrobe:add-item", { formId: item.id });
}

function renderVariants() {
  if (!state.variantItems.length) {
    variantList.innerHTML = '<p class="empty-list">Double-click a plugin item to add it to this variant.</p>';
    return;
  }
  variantList.replaceChildren(...state.variantItems.map((item) => {
    const row = document.createElement("div");
    row.className = "variant-row";
    row.innerHTML = `<span>${item.name}</span><small>${item.slot}</small>`;
    return row;
  }));
}

document.querySelectorAll(".nav-item").forEach((button) => {
  button.addEventListener("click", () => showScreen(button.dataset.screen));
});

document.querySelector("#enabled-toggle").addEventListener("change", (event) => {
  state.enabled = event.target.checked;
  send("options:set-enabled", { enabled: state.enabled });
});

pluginSelect.addEventListener("change", (event) => {
  state.selectedPlugin = event.target.value;
  renderItems();
  send("wardrobe:select-plugin", { plugin: state.selectedPlugin });
});

itemSearch.addEventListener("input", (event) => {
  state.search = event.target.value;
  renderItems();
});

document.querySelector("#close-menu").addEventListener("click", () => send("wardrobe:close"));
renderPlugins();
renderItems();
renderVariants();
