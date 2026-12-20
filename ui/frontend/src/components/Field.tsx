import type { ReactNode } from "react";

export function Field({ label, icon, actions, children }: { label: string; icon?: ReactNode; actions?: ReactNode; children: ReactNode }) {
  return (
    <div className="block text-[1.32rem]">
      <div className="mb-2 flex items-center gap-3 text-parchment">
        {icon && <span className="text-gold">{icon}</span>}
        <span>{label}</span>
        {actions && <span className="ml-auto flex items-center gap-2">{actions}</span>}
      </div>
      <span className="block">{children}</span>
    </div>
  );
}
