import { LegacyImport } from "./LegacyImport";

export function OptionsPanel({ enabled, hoverPreview, onEnabledChange, onHoverPreviewChange }: { enabled: boolean; hoverPreview: boolean; onEnabledChange: (enabled: boolean) => void; onHoverPreviewChange: (enabled: boolean) => void }) {
  return (
    <div className="m-10 flex flex-col gap-8 text-[2.4rem]">
      <label className="flex cursor-pointer items-center gap-8"><input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={enabled} onChange={(event) => onEnabledChange(event.target.checked)} />Enabled</label>
      <label className="flex cursor-pointer items-center gap-8"><input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={hoverPreview} onChange={(event) => onHoverPreviewChange(event.target.checked)} />Preview items on hover</label>
      <p className="max-w-3xl text-[1.25rem] text-parchment/60">Temporarily equips the hovered item on the preview dummy. This can be expensive for complex outfits.</p>
      <LegacyImport />
    </div>
  );
}
