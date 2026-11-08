# OpenIndiana

Work on the **OpenIndiana** virtual machine (VirtualBox on a Sun X7-2):

- our AMIX gcc cross toolchains (gcc 14, gcc 2.7) hosted on OpenIndiana
- oi-userland-style components published to a local IPS repository, built from pristine upstream sources plus patches
- ports of our AMIX work (CDE apps, tools)

See CLAUDE.md for systems, access and rules.

| Folder | Content |
|---|---|
| toolchains/ | cross toolchains hosted on OpenIndiana |
| packages/ | package recipes, one directory per component |
| ports/ | AMIX work ported to OpenIndiana |
| tools/ | helper scripts |
| notes/ | findings about the systems |
