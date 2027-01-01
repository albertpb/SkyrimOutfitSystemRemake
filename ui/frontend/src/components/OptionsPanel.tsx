import { LegacyImport } from "./LegacyImport";

export function OptionsPanel({ enabled, hoverPreview, showSlots, onEnabledChange, onHoverPreviewChange, onShowSlotsChange }: { enabled: boolean; hoverPreview: boolean; showSlots: boolean; onEnabledChange: (enabled: boolean) => void; onHoverPreviewChange: (enabled: boolean) => void; onShowSlotsChange: (enabled: boolean) => void }) {
  return (
    <div className="m-10 flex flex-col gap-8 text-[2.4rem]">
      <label className="flex cursor-pointer items-center gap-8"><input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={enabled} onChange={(event) => onEnabledChange(event.target.checked)} />Enabled</label>
      <label className="flex cursor-pointer items-center gap-8"><input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={hoverPreview} onChange={(event) => onHoverPreviewChange(event.target.checked)} />Preview items on hover</label>
      <p className="max-w-3xl text-[1.25rem] text-parchment/60">Temporarily equips the hovered item on the preview dummy. This can be expensive for complex outfits.</p>
      <label className="flex cursor-pointer items-center gap-8"><input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={showSlots} onChange={(event) => onShowSlotsChange(event.target.checked)} />Show body slots</label>
      <p className="max-w-3xl text-[1.25rem] text-parchment/60">Shows the body slots that each variant item is drawn in. Two items cannot be drawn in the same slot.</p>
      <LegacyImport />
    </div>
  );
}
