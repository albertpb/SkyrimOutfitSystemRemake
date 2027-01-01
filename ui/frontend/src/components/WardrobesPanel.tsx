import { Field } from "./Field";
import { Eye, EyeOff, Layers3, Minus, PackageOpen, Pencil, Plus, Puzzle, Search, Shirt, Weight, X } from "lucide-react";
import { SkyrimSelect } from "./SkyrimSelect";
import { OrnamentalCorners } from "./OrnamentalCorners";
import { PreviewArrows } from "./PreviewArrows";

export interface PluginInfo {
  name: string;
  type: "ESM" | "ESP" | "ESL";
  loadOrder: string;
  armorCount: number;
}

export interface ArmorInfo {
  name: string;
  plugin: string;
  formId: string;
  localId?: string;
  /** false while the plugin that provides the item is not loaded. */
  available?: boolean;
  /** Kept in the variant but not worn. */
  hidden?: boolean;
  /** Only for rings. Without it the ring is drawn where its author put it. */
  finger?: string;
  slot: string;
  type: string;
  weight: number;
}

const fingerOptions = [
  { value: "", label: "Default finger" },
  { value: "leftThumb", label: "Left thumb" },
  { value: "leftIndex", label: "Left index" },
  { value: "leftMiddle", label: "Left middle" },
  { value: "leftRing", label: "Left ring" },
  { value: "leftPinky", label: "Left pinky" },
  { value: "rightThumb", label: "Right thumb" },
  { value: "rightIndex", label: "Right index" },
  { value: "rightMiddle", label: "Right middle" },
  { value: "rightRing", label: "Right ring" },
  { value: "rightPinky", label: "Right pinky" }
];

/** Empty until the plugin has sent the slots, or when they are not to be shown. */
function describeSlots(item: ArmorInfo, slots?: number[]) {
  if (!slots) return "";
  if (!slots.length) return item.slot === "Ring" ? " · Not drawn, finger in use" : " · Not drawn, no free slot";
  return ` · ${slots.length > 1 ? "Slots" : "Slot"} ${slots.join(", ")}`;
}

export type PreviewSex = "female" | "male";

interface PreviewState {
  state: "idle" | "opening" | "shown" | "waiting" | "ended" | "unavailable";
  imageUrl?: string;
  reason?: string;
}

export function WardrobesPanel({ plugins, items, outfits, variants, selectedOutfit, selectedVariant, selectedPlugin, query, variantItems, slots, preview, previewSex, onPreviewSexChange, onPreviewOrbit, onItemHover, onOutfitSelect, onVariantSelect, onPluginSelect, onQueryChange, onItemAdd, onItemHiddenToggle, onItemFingerChange, onItemRemove, onOutfitAdd, onOutfitRename, onOutfitRemove, onVariantAdd, onVariantRename, onVariantRemove }: { plugins: PluginInfo[]; items: ArmorInfo[]; outfits: string[]; variants: string[]; selectedOutfit: string; selectedVariant: string; selectedPlugin: string; query: string; variantItems: ArmorInfo[]; slots?: Record<string, number[]>; preview: PreviewState; previewSex: PreviewSex; onPreviewSexChange: (sex: PreviewSex) => void; onPreviewOrbit: (dx: number) => void; onItemHover: (item: ArmorInfo | null) => void; onOutfitSelect: (outfit: string) => void; onVariantSelect: (variant: string) => void; onPluginSelect: (plugin: string) => void; onQueryChange: (query: string) => void; onItemAdd: (item: ArmorInfo) => void; onItemHiddenToggle: (formId: string) => void; onItemFingerChange: (formId: string, finger: string) => void; onItemRemove: (formId: string) => void; onOutfitAdd: () => void; onOutfitRename: () => void; onOutfitRemove: () => void; onVariantAdd: () => void; onVariantRename: () => void; onVariantRemove: () => void }) {
  const filteredItems = items.filter((item) => item.name.toLowerCase().includes(query.toLowerCase()));
  const visiblePlugins = plugins.filter((plugin) => plugin.armorCount > 0);
  const canAddItems = Boolean(selectedOutfit && selectedVariant);
  const pluginLabel = (plugin: PluginInfo) => `${plugin.name} (${plugin.type} · ${plugin.armorCount} items)`;
  const pluginOptions = visiblePlugins.map(pluginLabel);
  const selectPlugin = (label: string) => {
    const plugin = visiblePlugins.find((candidate) => pluginLabel(candidate) === label);
    if (plugin) onPluginSelect(plugin.name);
  };

  return (
    <div className="flex h-full min-h-0 flex-col">
      <div className="selector-bar grid grid-cols-[23rem_minmax(22rem,1fr)_minmax(28rem,1.15fr)] gap-0 px-3 py-4">
        <div className="px-3"><Field label="Outfit selector" icon={<Shirt size={25} />} actions={<><button className="selector-action" type="button" title="Add outfit" aria-label="Add outfit" onClick={onOutfitAdd}><Plus /></button><button className="selector-action" type="button" title="Rename outfit" aria-label="Rename outfit" disabled={!selectedOutfit} onClick={onOutfitRename}><Pencil /></button><button className="selector-action" type="button" title="Remove outfit" aria-label="Remove outfit" disabled={!selectedOutfit} onClick={onOutfitRemove}><Minus /></button></>}><SkyrimSelect options={outfits} value={selectedOutfit} placeholder="Select an outfit" searchable searchPlaceholder="Search outfits..." onChange={onOutfitSelect} /></Field></div>
        <div className="px-5"><Field label="Variant selector" icon={<Layers3 size={25} />} actions={<><button className="selector-action" type="button" title="Add variant" aria-label="Add variant" disabled={!selectedOutfit} onClick={onVariantAdd}><Plus /></button><button className="selector-action" type="button" title="Rename variant" aria-label="Rename variant" disabled={!selectedVariant || selectedVariant === "Default"} onClick={onVariantRename}><Pencil /></button><button className="selector-action" type="button" title="Remove variant" aria-label="Remove variant" disabled={!selectedVariant || selectedVariant === "Default"} onClick={onVariantRemove}><Minus /></button></>}><SkyrimSelect options={variants} value={selectedVariant} placeholder="Select a variant" searchable searchPlaceholder="Search variants..." onChange={onVariantSelect} /></Field></div>
        <div className="px-5"><Field label="Plugin selector" icon={<Puzzle size={25} />}><SkyrimSelect options={pluginOptions} placeholder="Select a plugin" searchable searchPlaceholder="Search plugins..." onChange={selectPlugin} /></Field></div>
      </div>

      <div className="wardrobe-grid grid min-h-0 flex-1 grid-cols-[23rem_minmax(22rem,1fr)_minmax(28rem,1.15fr)] gap-3 p-3">
        <section className="ornamental-panel relative p-3">
          <OrnamentalCorners />
          <div className="preview-stage flex h-full min-h-[34rem] flex-col items-center justify-center overflow-hidden">
            {preview.state === "shown" && preview.imageUrl && <img className="absolute inset-0 h-full w-full -translate-y-[15px] object-cover" src={preview.imageUrl} alt="Player character preview" draggable={false} />}
            {preview.state !== "shown" && <p className="relative max-w-[15rem] text-center text-[1.1rem] text-parchment/70">{preview.state === "opening" ? "Loading player preview..." : preview.state === "unavailable" ? "Phantasm is not available." : preview.state === "waiting" ? "Preview is waiting for the renderer." : "Player preview is unavailable."}</p>}
            <p className="relative mt-auto pb-16 text-center text-[1.38rem] uppercase tracking-[0.18em] text-gold/80">3D character preview</p>
            <div className="preview-sex" role="group" aria-label="Preview body">
              {(["female", "male"] as const).map((sex) => <button key={sex} type="button" aria-pressed={previewSex === sex} onClick={() => onPreviewSexChange(sex)}>{sex === "female" ? "Female" : "Male"}</button>)}
            </div>
            <PreviewArrows onOrbit={onPreviewOrbit} />
          </div>
        </section>

        <section className="ornamental-panel flex min-h-0 flex-col p-5">
          <OrnamentalCorners />
          <span className="skyrim-watermark" aria-hidden="true" />
          <header className="mb-5 flex items-center gap-3 text-[1.86rem] text-gold"><Shirt size={30} /><h2>Variant Items</h2></header>
          <p className="mb-6 text-[1.26rem] italic text-parchment/75">Double-click a plugin item to add it to this variant.</p>
          <div className="min-h-0 flex-1 space-y-2 overflow-y-auto pr-2">
            {variantItems.length ? variantItems.map((item) => (
              <article className="item-card flex items-center gap-4" key={item.formId}>
                <div className={`item-thumbnail ${item.available === false || item.hidden ? "opacity-50" : ""}`}><PackageOpen size={28} /></div>
                <div className="min-w-0 flex-1">
                  <div className={item.available === false || item.hidden ? "opacity-50" : ""}><h3 className="truncate text-[1.44rem]">{item.name}</h3><p className="text-[1.14rem] text-parchment/65">{item.available === false ? `Unavailable · ${item.plugin}` : item.hidden ? `Hidden · ${item.slot}` : `${item.slot}${describeSlots(item, slots?.[item.formId])}`}</p></div>
                  {item.slot === "Ring" && <div className="finger-select"><SkyrimSelect options={fingerOptions} value={item.finger ?? ""} onChange={(finger) => onItemFingerChange(item.formId, finger)} /></div>}
                </div>
                <button className="icon-button" onClick={() => onItemHiddenToggle(item.formId)} aria-pressed={Boolean(item.hidden)} aria-label={`Hide ${item.name}`} title={item.hidden ? "Show item" : "Hide item"}>{item.hidden ? <EyeOff size={18} /> : <Eye size={18} />}</button>
                <button className="icon-button" onClick={() => onItemRemove(item.formId)} aria-label={`Remove ${item.name}`}><X size={20} /></button>
              </article>
            )) : <p className="empty-state">No items in this variant.</p>}
          </div>
        </section>

        <section className="ornamental-panel flex min-h-0 flex-col p-5">
          <OrnamentalCorners />
          <span className="skyrim-watermark" aria-hidden="true" />
          <header className="mb-4 flex items-center gap-3 text-[1.86rem] text-gold"><Puzzle size={30} /><h2>Plugin Items</h2></header>
          <label className="search-box mb-4 flex items-center gap-3"><Search size={22} /><input placeholder="Search items..." value={query} onChange={(event) => onQueryChange(event.target.value)} /></label>
          <div className="space-y-1 overflow-y-auto pr-2">
            {!selectedPlugin && <p className="empty-state">Select a plugin to load its armor items.</p>}
            {selectedPlugin && !items.length && <p className="empty-state">No playable armor items found in this plugin.</p>}
            {filteredItems.map((item) => (
              <button className="plugin-item" key={item.formId} title={canAddItems ? "Double-click to add to this variant" : "Hover to preview. Select an outfit and variant to add it."} onMouseEnter={() => onItemHover(item)} onMouseLeave={() => onItemHover(null)} onDoubleClick={() => onItemAdd(item)}>
                <div className="item-thumbnail"><PackageOpen size={27} /></div>
                <div className="min-w-0 flex-1 text-left"><h3 className="truncate text-[1.38rem]">{item.name}</h3><p className="truncate text-[1.08rem] text-parchment/65">{item.plugin} · {item.type} · {item.formId}</p></div>
                <span className="slot-badge">{item.slot}</span>
                <span className="flex min-w-[4.5rem] items-center justify-end gap-2 text-[1.14rem]"><Weight size={16} />{item.weight.toFixed(1)}</span>
              </button>
            ))}
          </div>
        </section>
      </div>
    </div>
  );
}
