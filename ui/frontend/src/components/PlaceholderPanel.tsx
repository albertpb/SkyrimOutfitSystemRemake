import { OrnamentalCorners } from "./OrnamentalCorners";

export function PlaceholderPanel() {
  return <div className="ornamental-panel placeholder-panel m-6 flex h-[calc(100%-3rem)] items-center justify-center p-10"><OrnamentalCorners /><p className="text-center text-[2.2rem] text-base-content/70">This section will be connected to the SKSE plugin in a later iteration.</p></div>;
}
