import { useEffect, useState } from "react";
import { useChannel, useSend, useUIMode } from "@magelight/react";
import { ConfirmRemovalModal } from "./components/ConfirmRemovalModal";
import { HelpModal } from "./components/HelpModal";
import { OptionsPanel } from "./components/OptionsPanel";
import { AddNpcsPanel, type NearbyNpc } from "./components/AddNpcsPanel";
import { ManagedNpcsPanel, assignmentKeys, type ManagedNpc, type OutfitAssignment } from "./components/ManagedNpcsPanel";
import { Sidebar } from "./components/Sidebar";
import { TextInputModal } from "./components/TextInputModal";
import type { Screen } from "./components/types";
import { WardrobesPanel, type ArmorInfo, type PluginInfo, type PreviewSex } from "./components/WardrobesPanel";

interface ArmorListPayload {
  plugin: string;
  items: ArmorInfo[];
}

interface PreviewPayload {
  state: "idle" | "opening" | "shown" | "waiting" | "ended" | "unavailable";
  imageUrl?: string;
  reason?: string;
}

interface StoredVariant { name: string; items: ArmorInfo[]; }
interface StoredOutfit { name: string; variants: StoredVariant[]; }
interface StoredWardrobes { enabled: boolean; outfits: StoredOutfit[]; hoverPreview: boolean; showSlots?: boolean; previewSex?: PreviewSex; managedNpcs: ManagedNpc[]; revision?: number; canShowOutfits?: boolean; }

export function App() {
  const send = useSend();
  const uiMode = useUIMode();
  const plugins = useChannel<PluginInfo[]>("plugins:list", []);
  const armorList = useChannel<ArmorListPayload>("items:list", { plugin: "", items: [] });
  const preview = useChannel<PreviewPayload>("preview:state", { state: "idle" });
  const storedWardrobes = useChannel<StoredWardrobes | null>("outfits:state", null);
  const variantSlots = useChannel<Record<string, number[]>>("variant:slots", {});
  const nearbyNpcs = useChannel<NearbyNpc[]>("npcs:nearby", []);
  const [screen, setScreen] = useState<Screen>("wardrobes");
  const [enabled, setEnabled] = useState(true);
  const [query, setQuery] = useState("");
  const [outfits, setOutfits] = useState<string[]>([]);
  const [outfitVariants, setOutfitVariants] = useState<Record<string, string[]>>({});
  const [selectedOutfit, setSelectedOutfit] = useState("");
  const [selectedVariant, setSelectedVariant] = useState("");
  const [showHelp, setShowHelp] = useState(false);
  const [showAddOutfit, setShowAddOutfit] = useState(false);
  const [showAddVariant, setShowAddVariant] = useState(false);
  const [showRenameOutfit, setShowRenameOutfit] = useState(false);
  const [showRemoveOutfit, setShowRemoveOutfit] = useState(false);
  const [showRenameVariant, setShowRenameVariant] = useState(false);
  const [showRemoveVariant, setShowRemoveVariant] = useState(false);
  const [selectedPlugin, setSelectedPlugin] = useState("");
  const [variantItems, setVariantItems] = useState<Record<string, ArmorInfo[]>>({});
  const [hoveredItem, setHoveredItem] = useState<ArmorInfo | null>(null);
  const [hoverPreview, setHoverPreview] = useState(false);
  const [showSlots, setShowSlots] = useState(false);
  const [previewSex, setPreviewSex] = useState<PreviewSex>("female");
  // The plugin raises the revision when it changes the outfits itself (an import); they are then loaded again.
  const [loadedRevision, setLoadedRevision] = useState<number | null>(null);
  const wardrobesLoaded = loadedRevision !== null;
  const [managedNpcs, setManagedNpcs] = useState<ManagedNpc[]>([]);
  const [npcRadius, setNpcRadius] = useState(15);
  const showsNpcs = screen === "add-npcs" || screen === "managed-npcs";

  useEffect(() => send("plugins:request"), [send]);
  useEffect(() => send("outfits:request"), [send]);
  useEffect(() => {
    if (!storedWardrobes) return;
    const revision = storedWardrobes.revision ?? 0;
    if (loadedRevision === revision) return;
    const nextVariants: Record<string, string[]> = {};
    const nextItems: Record<string, ArmorInfo[]> = {};
    for (const outfit of storedWardrobes.outfits) {
      nextVariants[outfit.name] = outfit.variants.map((variant) => variant.name);
      for (const variant of outfit.variants) nextItems[`${outfit.name}\u0000${variant.name}`] = variant.items;
    }
    setOutfits(storedWardrobes.outfits.map((outfit) => outfit.name));
    setOutfitVariants(nextVariants);
    setVariantItems(nextItems);
    setEnabled(storedWardrobes.enabled ?? true);
    setHoverPreview(storedWardrobes.hoverPreview);
    setShowSlots(storedWardrobes.showSlots ?? false);
    setPreviewSex(storedWardrobes.previewSex ?? "female");
    setManagedNpcs(storedWardrobes.managedNpcs ?? []);
    setLoadedRevision(revision);
  }, [storedWardrobes, loadedRevision]);
  useEffect(() => {
    if (!storedWardrobes) return;
    const incoming = storedWardrobes.managedNpcs ?? [];
    setManagedNpcs((current) => JSON.stringify(current) === JSON.stringify(incoming) ? current : incoming);
  }, [storedWardrobes]);
  // Characters move and unload, so scan again whenever a panel that lists them comes on screen.
  useEffect(() => {
    if (uiMode && showsNpcs) send("npcs:request", { radius: npcRadius });
  }, [send, uiMode, showsNpcs, npcRadius]);
  // The host loads this page in the background, so mounting does not mean that the wardrobe is on screen.
  useEffect(() => {
    if (!uiMode) return;
    send("preview:open");
    return () => send("preview:close");
  }, [send, uiMode]);

  const selectPlugin = (plugin: string) => {
    setSelectedPlugin(plugin);
    setQuery("");
    send("plugins:select", plugin);
  };

  const variantKey = (outfit: string, variant: string) => `${outfit}\u0000${variant}`;
  const selectedItems = selectedOutfit && selectedVariant ? variantItems[variantKey(selectedOutfit, selectedVariant)] ?? [] : [];
  const wornItems = selectedItems.filter((item) => !item.hidden);
  const previewItems = hoverPreview && hoveredItem && !wornItems.some((item) => item.formId === hoveredItem.formId) ? [...wornItems, hoveredItem] : wornItems;
  const toPieces = (pieces: ArmorInfo[]) => pieces.filter((item) => item.available !== false).map(({ formId, finger }) => ({ formId, finger }));
  const previewPieces = toPieces(previewItems);
  const previewKey = JSON.stringify(previewPieces);
  const wornPieces = toPieces(wornItems);
  const wornKey = JSON.stringify(wornPieces);

  useEffect(() => setHoveredItem(null), [selectedOutfit, selectedVariant, selectedPlugin]);

  useEffect(() => {
    if (wardrobesLoaded) send("preview:set-sex", { sex: previewSex });
  }, [send, wardrobesLoaded, previewSex]);

  useEffect(() => {
    // The short delay merges leaving one item and entering the next into a single change. The picture updates with
    // it; the later refreshes only matter for models that the game still had to load.
    const timers = [
      window.setTimeout(() => send("preview:set-items", { items: previewPieces }), 20),
      window.setTimeout(() => send("preview:refresh"), 250),
      window.setTimeout(() => send("preview:refresh"), 1000)
    ];
    return () => timers.forEach((timer) => window.clearTimeout(timer));
  }, [send, previewKey, previewSex]);

  // The plugin chooses the slot of each ring from those that the other items leave free.
  useEffect(() => {
    if (uiMode && showSlots && wornPieces.length) send("variant:slots-request", { items: wornPieces });
  }, [send, uiMode, showSlots, wornKey]);

  useEffect(() => {
    if (loadedRevision === null) return;
    send("outfits:save", {
      revision: loadedRevision,
      enabled,
      hoverPreview,
      showSlots,
      previewSex,
      managedNpcs,
      outfits: outfits.map((name) => ({
        name,
        variants: (outfitVariants[name] ?? ["Default"]).map((variant) => ({ name: variant, items: variantItems[variantKey(name, variant)] ?? [] }))
      }))
    });
  }, [send, loadedRevision, enabled, hoverPreview, showSlots, previewSex, managedNpcs, outfits, outfitVariants, variantItems]);

  const addItem = (item: ArmorInfo) => {
    if (!selectedOutfit || !selectedVariant) return;
    const key = variantKey(selectedOutfit, selectedVariant);
    setVariantItems((current) => {
      const items = current[key] ?? [];
      return items.some((currentItem) => currentItem.formId === item.formId) ? current : { ...current, [key]: [...items, item] };
    });
  };

  const toggleItemHidden = (formId: string) => {
    if (!selectedOutfit || !selectedVariant) return;
    const key = variantKey(selectedOutfit, selectedVariant);
    setVariantItems((current) => ({ ...current, [key]: (current[key] ?? []).map((item) => item.formId === formId ? { ...item, hidden: !item.hidden } : item) }));
  };

  const setItemFinger = (formId: string, finger: string) => {
    if (!selectedOutfit || !selectedVariant) return;
    const key = variantKey(selectedOutfit, selectedVariant);
    setVariantItems((current) => ({ ...current, [key]: (current[key] ?? []).map((item) => item.formId === formId ? { ...item, finger: finger || undefined } : item) }));
  };

  const removeItem = (formId: string) => {
    if (!selectedOutfit || !selectedVariant) return;
    const key = variantKey(selectedOutfit, selectedVariant);
    setVariantItems((current) => ({ ...current, [key]: (current[key] ?? []).filter((item) => item.formId !== formId) }));
    send("wardrobe:remove-item", { formId });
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

  const updateAssignments = (update: (assignment: OutfitAssignment) => OutfitAssignment) =>
    setManagedNpcs((current) => current.map((npc) => ({ ...npc, ...Object.fromEntries(assignmentKeys.map((key) => [key, update(npc[key])])) })));

  // Variants, items and NPC assignments all refer to the outfit by name, so they move together in a single save.
  const renameOutfit = (name: string) => {
    setShowRenameOutfit(false);
    if (!selectedOutfit || name === selectedOutfit || outfits.includes(name)) return;
    const oldPrefix = variantKey(selectedOutfit, "");
    setOutfits((current) => current.map((outfit) => outfit === selectedOutfit ? name : outfit));
    setOutfitVariants((current) => Object.fromEntries(Object.entries(current).map(([outfit, variants]) => [outfit === selectedOutfit ? name : outfit, variants])));
    setVariantItems((current) => Object.fromEntries(Object.entries(current).map(([key, items]) => [key.startsWith(oldPrefix) ? variantKey(name, key.slice(oldPrefix.length)) : key, items])));
    updateAssignments((assignment) => assignment.outfit === selectedOutfit ? { ...assignment, outfit: name } : assignment);
    setSelectedOutfit(name);
  };

  const removeOutfit = () => {
    if (!selectedOutfit) return;
    setOutfits((current) => current.filter((outfit) => outfit !== selectedOutfit));
    setOutfitVariants((current) => {
      const next = { ...current };
      delete next[selectedOutfit];
      return next;
    });
    // Drop the items too, or a new outfit with the same name would get them back.
    setVariantItems((current) => Object.fromEntries(Object.entries(current).filter(([key]) => !key.startsWith(variantKey(selectedOutfit, "")))));
    send("outfit:remove", { name: selectedOutfit });
    setSelectedOutfit("");
    setSelectedVariant("");
    setShowRemoveOutfit(false);
  };
  const countUsers = (matches: (assignment: OutfitAssignment) => boolean) =>
    managedNpcs.filter((npc) => assignmentKeys.some((key) => matches(npc[key]))).length;
  const usersWarning = (count: number) => count > 0 && <p>{count === 1 ? "1 managed character uses it and will lose it." : `${count} managed characters use it and will lose it.`}</p>;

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

  const renameVariant = (name: string) => {
    setShowRenameVariant(false);
    const variants = outfitVariants[selectedOutfit] ?? [];
    if (!selectedVariant || selectedVariant === "Default" || variants.includes(name)) return;
    const oldKey = variantKey(selectedOutfit, selectedVariant);
    setOutfitVariants((current) => ({ ...current, [selectedOutfit]: (current[selectedOutfit] ?? []).map((variant) => variant === selectedVariant ? name : variant) }));
    setVariantItems((current) => Object.fromEntries(Object.entries(current).map(([key, items]) => [key === oldKey ? variantKey(selectedOutfit, name) : key, items])));
    updateAssignments((assignment) => assignment.outfit === selectedOutfit && assignment.variant === selectedVariant ? { ...assignment, variant: name } : assignment);
    setSelectedVariant(name);
  };

  const removeVariant = () => {
    if (!selectedOutfit || !selectedVariant || selectedVariant === "Default") return;
    setOutfitVariants((current) => ({
      ...current,
      [selectedOutfit]: (current[selectedOutfit] ?? []).filter((variant) => variant !== selectedVariant)
    }));
    setVariantItems((current) => {
      const next = { ...current };
      delete next[variantKey(selectedOutfit, selectedVariant)];
      return next;
    });
    send("variant:remove", { outfit: selectedOutfit, name: selectedVariant });
    setSelectedVariant("Default");
    setShowRemoveVariant(false);
  };

  return (
    <main className="app-shell nordic-background h-screen w-screen overflow-hidden text-base-content">
      <header className="hero-header flex h-[6.5rem] items-center px-8">
        <div className="logo-rune mr-6"><span>S</span></div>
        <div className="uppercase tracking-[0.16em]"><strong className="block text-[2.7rem] font-normal text-parchment">SOS</strong><span className="wordmark-subtitle text-[1.2rem] text-parchment/85">Skyrim Outfit System</span></div>
        {storedWardrobes?.canShowOutfits === false && <p className="outfits-disabled" role="alert"><strong>Outfits are turned off.</strong> Another mod probably changes the same part of the game, such as Dynamic Armor Variants. Your outfits are kept, but they will not be shown.</p>}
        <div className="ml-auto flex gap-3"><button className="header-button tooltip tooltip-left" data-tip="How to use" aria-label="How to use" onClick={() => setShowHelp(true)}>?</button><button className="header-button tooltip tooltip-left" data-tip="Close" aria-label="Close" onClick={() => send("wardrobe:close")}>X</button></div>
      </header>
      <div className="app-layout grid h-[calc(100vh-6.5rem)] grid-cols-[15rem_minmax(0,1fr)]">
        <Sidebar screen={screen} onScreenChange={setScreen} />
        <section className="min-h-0 overflow-hidden">
          {screen === "options" && <OptionsPanel enabled={enabled} hoverPreview={hoverPreview} showSlots={showSlots} onShowSlotsChange={setShowSlots} onEnabledChange={setEnabled} onHoverPreviewChange={(checked) => { setHoverPreview(checked); if (!checked) setHoveredItem(null); }} />}
          {screen === "wardrobes" && <WardrobesPanel plugins={plugins} items={armorList.plugin === selectedPlugin ? armorList.items : []} outfits={outfits} variants={selectedOutfit ? outfitVariants[selectedOutfit] ?? ["Default"] : []} selectedOutfit={selectedOutfit} selectedVariant={selectedVariant} selectedPlugin={selectedPlugin} query={query} variantItems={selectedItems} slots={showSlots ? variantSlots : undefined} preview={preview} previewSex={previewSex} onPreviewSexChange={setPreviewSex} onPreviewOrbit={(dx) => send("preview:orbit", { dx, dy: 0 })} onItemHover={hoverPreview ? setHoveredItem : () => undefined} onOutfitSelect={selectOutfit} onVariantSelect={setSelectedVariant} onPluginSelect={selectPlugin} onQueryChange={setQuery} onItemAdd={addItem} onItemHiddenToggle={toggleItemHidden} onItemFingerChange={setItemFinger} onItemRemove={removeItem} onOutfitAdd={() => setShowAddOutfit(true)} onOutfitRename={() => setShowRenameOutfit(true)} onOutfitRemove={() => setShowRemoveOutfit(true)} onVariantAdd={() => setShowAddVariant(true)} onVariantRename={() => setShowRenameVariant(true)} onVariantRemove={() => setShowRemoveVariant(true)} />}
          {screen === "add-npcs" && <AddNpcsPanel radius={npcRadius} onRadiusChange={setNpcRadius} npcs={nearbyNpcs} managedNpcIds={managedNpcs.map((npc) => npc.formId)} />}
          {screen === "managed-npcs" && <ManagedNpcsPanel npcs={managedNpcs} nearbyNpcs={nearbyNpcs} outfits={outfits.map((name) => ({ name, variants: outfitVariants[name] ?? ["Default"] }))} />}
        </section>
      </div>
      {showHelp && <HelpModal onClose={() => setShowHelp(false)} />}
      {showAddOutfit && <TextInputModal title="Create outfit" label="Outfit name" takenNames={outfits} placeholder="Enter a name..." confirmLabel="Create" onConfirm={addOutfit} onClose={() => setShowAddOutfit(false)} />}
      {showRenameOutfit && selectedOutfit && <TextInputModal title="Rename outfit" label="Outfit name" confirmLabel="Rename" initialValue={selectedOutfit} takenNames={outfits.filter((name) => name !== selectedOutfit)} onConfirm={renameOutfit} onClose={() => setShowRenameOutfit(false)} />}
      {showRemoveOutfit && selectedOutfit && <ConfirmRemovalModal title="Remove outfit" onConfirm={removeOutfit} onClose={() => setShowRemoveOutfit(false)}>
        <p>Remove <strong>{selectedOutfit}</strong> and all its variants? This cannot be undone.</p>
        {usersWarning(countUsers(({ outfit }) => outfit === selectedOutfit))}
      </ConfirmRemovalModal>}
      {showRenameVariant && selectedVariant && <TextInputModal title="Rename variant" label="Variant name" confirmLabel="Rename" initialValue={selectedVariant} takenNames={(outfitVariants[selectedOutfit] ?? []).filter((name) => name !== selectedVariant)} onConfirm={renameVariant} onClose={() => setShowRenameVariant(false)} />}
      {showRemoveVariant && selectedOutfit && selectedVariant && <ConfirmRemovalModal title="Remove variant" onConfirm={removeVariant} onClose={() => setShowRemoveVariant(false)}>
        <p>Remove the variant <strong>{selectedVariant}</strong> from <strong>{selectedOutfit}</strong>? This cannot be undone.</p>
        {usersWarning(countUsers(({ outfit, variant }) => outfit === selectedOutfit && variant === selectedVariant))}
      </ConfirmRemovalModal>}
      {showAddVariant && <TextInputModal title="Create variant" label="Variant name" takenNames={outfitVariants[selectedOutfit] ?? []} placeholder="Enter a name..." confirmLabel="Create" onConfirm={addVariant} onClose={() => setShowAddVariant(false)} />}
    </main>
  );
}
