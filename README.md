# resolve-film-look-plugin

DaVinci Resolve용 오픈소스 필름 룩 OpenFX 플러그인입니다. Resolve 무료판에서 노드 하나로 필름 스톡 색, 할레이션, 블룸, 그레인, 렌즈·시간 특성을 적용하는 것을 목표로 합니다.

현재 설계 단계입니다. 설계 문서는 [docs/DESIGN.md](docs/DESIGN.md)를 참고해 주세요.

## 기반 프로젝트

- [amateurmenace/Speak](https://github.com/amateurmenace/Speak) (MIT): 필름 톤·할레이션·그레인 엔진
- [AllastorV/Fixer](https://github.com/AllastorV/Fixer) (Apache 2.0): 필름 스톡 datasheet 데이터와 스펙트럼 시뮬레이션

Kodak, Fujifilm, Ilford, Blackmagic Design과 관계없는 프로젝트입니다.
