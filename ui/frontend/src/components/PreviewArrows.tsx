import { ChevronLeft, ChevronRight } from "lucide-react";

export function PreviewArrows({ onOrbit }: { onOrbit: (dx: number) => void }) {
  return <>
    <button className="preview-arrow left-5" aria-label="Rotate preview left" onClick={() => onOrbit(-30)}><ChevronLeft /></button>
    <button className="preview-arrow right-5" aria-label="Rotate preview right" onClick={() => onOrbit(30)}><ChevronRight /></button>
  </>;
}
