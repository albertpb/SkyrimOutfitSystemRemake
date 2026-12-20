import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";
import tailwindcss from "@tailwindcss/vite";
import { magelight } from "@magelight/vite-plugin";

export default defineConfig({
  plugins: [
    react(),
    tailwindcss(),
    magelight({ entries: { wardrobe: "index.html" }, outDir: "../generated" })
  ]
});
