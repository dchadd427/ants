# Stage four pizza crust

Issue #316 covers the 77-spoke stage four mesh. Preserve the original separately. With Python, NumPy, SciPy, Pillow and trimesh installed, run the following from the repository root.

~~~sh
python tools/pizza_crust.py original.glb hyper_pizza_s4.glb
~~~

The source SHA-256 is 085ce8ca3cefff0e95a9b8969b1c8da9a933b024c4954c4df08a0e2bebbfffc5. The generator reads its baked photo atlas, combines irregular crops and creates a single continuous chart across the shoulder and rolled wall. Bubble displacement fades near the fractured ends. Existing torn sides, cheese, sauce and their material extensions stay intact.

A first check caught stale accessor limits. Recalculating those limits cleared the validation errors. Pinning the middle row caused a crease in the rear view. Sharing its motion and normals across both surfaces removed that crease. The rear and oblique Cycles views were checked at 32 samples. All six bounds match the input, with minimum Y zero. Khronos reported zero errors and warnings. Standalone studio build only.
