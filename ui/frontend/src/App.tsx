import { useEffect, useState } from "react";
import { useChannel, useSend } from "@magelight/react";
import { OptionsPanel } from "./components/OptionsPanel";
import { PlaceholderPanel } from "./components/PlaceholderPanel";
import { Sidebar } from "./components/Sidebar";
import { TextInputModal } from "./components/TextInputModal";
import type { Screen } from "./components/types";
import { WardrobesPanel, type ArmorInfo, type PluginInfo } from "./components/WardrobesPanel";

interface ArmorListPayload {
  plugin: string;
  items: ArmorInfo[];
}

export function App() {
  const send = useSend();
  const plugins = useChannel<PluginInfo[]>("plugins:list", []);
  const armorList = useChannel<ArmorListPayload>("items:list", { plugin: "", items: [] });
  const [screen, setScreen] = useState<Screen>("wardrobes");
  const [enabled, setEnabled] = useState(true);
  const [query, setQuery] = useState("");
  const [outfits, setOutfits] = useState<string[]>([]);
  const [outfitVariants, setOutfitVariants] = useState<Record<string, string[]>>({});
  const [selectedOutfit, setSelectedOutfit] = useState("");
  const [selectedVariant, setSelectedVariant] = useState("");
  const [showAddOutfit, setShowAddOutfit] = useState(false);
  const [showAddVariant, setShowAddVariant] = useState(false);
  const [selectedPlugin, setSelectedPlugin] = useState("");
  const [variantItems, setVariantItems] = useState<string[]>([]);

  useEffect(() => send("plugins:request"), [send]);

  const selectPlugin = (plugin: string) => {
    setSelectedPlugin(plugin);
    setQuery("");
    send("plugins:select", plugin);
  };

  const addItem = (name: string) => {
    setVariantItems((current) => current.includes(name) ? current : [...current, name]);
  };

  const toggleEnabled = (checked: boolean) => {
    setEnabled(checked);
    send("options:set-enabled", { enabled: checked });
  };

  const removeItem = (name: string) => {
    setVariantItems((current) => current.filter((item) => item !== name));
    send("wardrobe:remove-item", { name });
  };

  const addOutfit = (name: string) => {
    setOutfits((current) => current.includes(name) ? current : [...current, name]);
    setOutfitVariants((current) => current[name] ? current : { ...current, [name]: ["Default"] });
    setSelectedOutfit(name);
    setSelectedVariant("Default");
    setShowAddOutfit(false);
    send("outfit:add", { name });
  };

  const selectOutfit = (name: string) => {
    setSelectedOutfit(name);
    setSelectedVariant(outfitVariants[name]?.[0] ?? "Default");
  };

  const removeOutfit = () => {
    if (!selectedOutfit) return;
    setOutfits((current) => current.filter((outfit) => outfit !== selectedOutfit));
    setOutfitVariants((current) => {
      const next = { ...current };
      delete next[selectedOutfit];
      return next;
    });
    send("outfit:remove", { name: selectedOutfit });
    setSelectedOutfit("");
    setSelectedVariant("");
  };

  const addVariant = (name: string) => {
    if (!selectedOutfit) return;
    setOutfitVariants((current) => {
      const variants = current[selectedOutfit] ?? ["Default"];
      return variants.includes(name) ? current : { ...current, [selectedOutfit]: [...variants, name] };
    });
    setSelectedVariant(name);
    setShowAddVariant(false);
    send("variant:add", { outfit: selectedOutfit, name });
  };

  const removeVariant = () => {
    if (!selectedOutfit || !selectedVariant || selectedVariant === "Default") return;
    setOutfitVariants((current) => ({
      ...current,
      [selectedOutfit]: (current[selectedOutfit] ?? []).filter((variant) => variant !== selectedVariant)
    }));
    send("variant:remove", { outfit: selectedOutfit, name: selectedVariant });
    setSelectedVariant("Default");
  };

  return (
    <main className="app-shell nordic-background h-screen w-screen overflow-hidden text-base-content">
      <header className="hero-header flex h-[6.5rem] items-center px-8">
        <div className="logo-rune mr-6"><span>S</span></div>
        <div className="uppercase tracking-[0.16em]"><strong className="block text-[2.7rem] font-normal text-parchment">SOS</strong><span className="wordmark-subtitle text-[1.2rem] text-parchment/85">Skyrim Outfit System</span></div>
        <div className="ml-auto flex gap-3"><button className="header-button">?</button><button className="header-button" onClick={() => send("wardrobe:close")}>X</button></div>
      </header>
      <div className="app-layout grid h-[calc(100vh-6.5rem)] grid-cols-[15rem_minmax(0,1fr)]">
        <Sidebar screen={screen} onScreenChange={setScreen} onClose={() => send("wardrobe:close")} />
        <section className="min-h-0 overflow-hidden">
          {screen === "options" && <OptionsPanel enabled={enabled} onEnabledChange={toggleEnabled} />}
          {screen === "wardrobes" && <WardrobesPanel plugins={plugins} items={armorList.plugin === selectedPlugin ? armorList.items : []} outfits={outfits} variants={selectedOutfit ? outfitVariants[selectedOutfit] ?? ["Default"] : []} selectedOutfit={selectedOutfit} selectedVariant={selectedVariant} selectedPlugin={selectedPlugin} query={query} variantItems={variantItems} onOutfitSelect={selectOutfit} onVariantSelect={setSelectedVariant} onPluginSelect={selectPlugin} onQueryChange={setQuery} onItemAdd={addItem} onItemRemove={removeItem} onOutfitAdd={() => setShowAddOutfit(true)} onOutfitRemove={removeOutfit} onVariantAdd={() => setShowAddVariant(true)} onVariantRemove={removeVariant} />}
          {(screen === "add-npcs" || screen === "managed-npcs") && <PlaceholderPanel />}
        </section>
      </div>
      {showAddOutfit && <TextInputModal title="Create outfit" label="Outfit name" placeholder="Enter a name..." confirmLabel="Create" onConfirm={addOutfit} onClose={() => setShowAddOutfit(false)} />}
      {showAddVariant && <TextInputModal title="Create variant" label="Variant name" placeholder="Enter a name..." confirmLabel="Create" onConfirm={addVariant} onClose={() => setShowAddVariant(false)} />}
    </main>
  );
}
