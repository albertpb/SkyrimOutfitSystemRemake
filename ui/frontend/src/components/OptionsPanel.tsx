export function OptionsPanel({ enabled, onEnabledChange }: { enabled: boolean; onEnabledChange: (enabled: boolean) => void }) {
  return (
    <label className="m-10 flex cursor-pointer items-center gap-8 text-[2.4rem]">
      <input className="checkbox checkbox-warning h-12 w-12" type="checkbox" checked={enabled} onChange={(event) => onEnabledChange(event.target.checked)} />
      Enabled
    </label>
  );
}
