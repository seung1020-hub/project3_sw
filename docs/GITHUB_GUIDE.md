# GitHub 사용 가이드 — 소프트웨어 업데이트와 로그 공유

저장소: https://github.com/seung1020-hub/project3_sw

## 0. 무엇을 어디에

| 하고 싶은 것 | 어디에 | 누가 |
|---|---|---|
| 문제 알리기 | **Issues** 에 새 이슈 | 누구나 |
| 문제 로그·배선 사진 | 그 **이슈 본문/댓글에 첨부** | 누구나 |
| 기준값을 정한 측정 로그 | `docs/measurements/` 에 **커밋** | 측정한 사람 |
| 코드 수정 | **브랜치 → Pull request(PR)** | 수정한 사람 |
| 새 버전 배포 (v1.1 등) | **태그 + Release** (zip 첨부) | 노승연 |
| 버전별 변경 내용 | `docs/CHANGELOG.md` | PR 올린 사람 |

단톡방은 알림만 씁니다 (이슈 링크, PR 링크, Release 링크).

### 용어

| 용어 | 뜻 | 비유 |
|---|---|---|
| 저장소 (repository) | 프로젝트 폴더 + 모든 변경 기록 | 공유 폴더 |
| 커밋 (commit) | 지금까지 고친 내용을 **메시지와 함께 한 번 저장**한 것. 누가, 언제, 무엇을, 왜 바꿨는지 남고 언제든 그 시점으로 돌아갈 수 있음 | 게임 세이브 포인트 |
| 푸시 (push) | 내 PC의 커밋을 GitHub에 올림 | 업로드 |
| 풀 (pull) | GitHub의 새 커밋을 내 PC로 받음 | 다운로드 |
| 클론 (clone) | 저장소를 처음 내 PC로 통째로 복사 | 처음 다운로드 |
| 브랜치 (branch) | main을 건드리지 않고 따로 고치는 작업 줄기 | 사본에서 작업 |
| PR (pull request) | "내 브랜치를 main에 합쳐 주세요" 요청. 바뀐 줄을 보고 확인 후 합침 | 결재 요청 |
| 머지 (merge) | 브랜치를 main에 합침 | 결재 승인 |
| 태그 (tag) | 특정 커밋에 붙인 버전 이름 (v1.0, v1.1) | 책갈피 |
| 릴리스 (release) | 태그 + 설명 + 첨부 파일(zip)을 묶어 배포하는 페이지 | 배포판 |
| 이슈 (issue) | 문제·할 일을 적는 게시글. 번호(#12)로 커밋·PR과 연결 | 게시판 글 |

흐름: **수정 → 커밋 (PC에 저장) → 푸시 (GitHub에 올림) → PR → 머지 (main에 반영)**

---

## 1. 처음 한 번

1. GitHub 가입 → 아이디를 노승연에게 알려 주기 → 메일로 온 **초대 수락** (Collaborator)
2. **GitHub Desktop** 설치: https://desktop.github.com → GitHub 계정으로 로그인
3. File → Clone repository → `seung1020-hub/project3_sw` → 내 PC 폴더 선택 → Clone

> 명령어가 편하면 `git clone https://github.com/seung1020-hub/project3_sw.git` 도 같습니다.
> 보기·이슈 등록만 할 거면 1번(초대)만 하면 됩니다.

---

## 2. 문제 알리기 (Issue)

1. 저장소 → **Issues** → **New issue** → "문제 보고" 양식 선택
2. 제목: `[보드] [몇 장 몇 단계] 증상 한 줄`
   - 예: `[Nucleo] [4장 2단계] 사진 첫 줄만 들어옴`
3. 본문 양식 채우기: 한 일 / 기대 결과 / 실제 결과 / 버전(태그나 커밋) / 배선 변경 여부
4. **로그 첨부**: 로그 파일을 본문 입력칸에 **끌어다 놓기** (업로드되면 링크가 자동으로 들어감)
   - 로그 위치: `pc_tools/logs/session_*.log` (run_monitor 사용 시 자동 저장)
   - 터미널에서 복사한 로그는 `.txt` 로 저장해서 첨부. 짧으면 본문에 아래처럼 붙여 넣기

     ````
     ```
     (로그 붙여넣기)
     ```
     ````
   - 25 MB 넘으면 zip 으로 묶어서 첨부
5. **배선 사진**도 같은 방법으로 끌어다 놓기
6. 해결되면: 무엇을 바꿨는지 댓글 남기고 **Close issue** (PR로 고쳤으면 자동으로 닫힘, 4장 참고)

### 로그 파일 이름 규칙

`날짜_보드_시험.log` — 예: `20261212_nucleo_T3.log`, `20261212_zybo_safe.log`

---

## 3. 측정 로그 올리기 (기준값 정할 때)

문제 보고용이 아니라 **값을 정한 근거**가 되는 로그는 저장소에 남깁니다. (`pc_tools/logs/` 는 저장소에 안 올라가게 막혀 있어서 복사해야 합니다.)

1. 로그를 `docs/measurements/logs/` 로 복사 (이름 규칙 위와 같음)
2. `docs/measurements/v1_결과.md` 에 결과 표 한 줄 추가: 시험 번호, 값, 로그 파일 이름, 어디에 반영했는지
3. 커밋 메시지: `측정: T3 카메라 빨강 기준값 (red_min=170)`
4. Push (아래 4장 5번과 같은 방법)

---

## 4. 소프트웨어 업데이트 (코드 수정)

**main 에 바로 올리지 않습니다.** 브랜치에서 고치고 PR 로 합칩니다.

| 단계 | GitHub Desktop | 명령어 |
|---|---|---|
| 1. 최신 받기 | Current branch = `main` → **Fetch origin** → **Pull** | `git switch main` → `git pull` |
| 2. 브랜치 만들기 | Current branch → **New branch** → 이름 입력 | `git switch -c v1/nucleo-stream` |
| 3. 수정·빌드·시험 | (평소대로) | |
| 4. 커밋 | 왼쪽 아래 Summary 에 메시지 → **Commit** | `git add .` → `git commit -m "..."` |
| 5. 올리기 | **Publish branch** (두 번째부터 **Push origin**) | `git push -u origin 브랜치이름` |
| 6. PR 만들기 | **Create Pull Request** → 브라우저에서 양식 채우기 | GitHub 웹에서 Compare & pull request |
| 7. 합치기 | 노승연이 확인 후 **Merge** | |

### 이름·메시지 규칙

- **브랜치**: `버전/보드-기능` — 예: `v1/nucleo-stream`, `v1/ground-laptime`, `v2/zybo-safe-suspend`, `fix/nucleo-vsync`
- **커밋**: `보드: 무엇을` — 예: `nucleo: 연속 사진 전송 명령 추가`
  - 이슈를 고친 커밋이면 끝에 번호: `nucleo: VSYNC 대기 시간 수정 (#12)`
- **PR 본문**: 양식(무엇을 / 왜 / 어떻게 확인했나 / 다른 보드 영향)을 채우고, 이슈를 고쳤으면 `Fixes #12` 를 적음 → 합치면 이슈가 자동으로 닫힘
- **CHANGELOG**: PR 안에서 `docs/CHANGELOG.md` 의 다음 버전 표에 한 줄 추가

### 올리면 안 되는 것

- 빌드 결과물(`build/`, `Debug/`, `.elf`, `.o` 등) — `.gitignore` 로 대부분 막혀 있음. 커밋 전 변경 목록에 이상한 파일이 없는지 확인
- 비밀번호, 개인 연락처

### 충돌이 나면

같은 파일의 같은 줄을 두 사람이 고치면 PR 에 "conflict" 가 뜹니다. 혼자 해결하기 어려우면 PR 댓글로 알리고 노승연과 같이 정리합니다.

---

## 5. 새 버전 배포 (노승연)

1. 그 버전에 들어갈 PR 을 모두 main 에 합침
2. `docs/CHANGELOG.md` 에서 "예정" 을 버전 번호와 날짜로 바꿈
3. 태그: GitHub → **Releases** → **Draft a new release** → Choose a tag 에 `v1.1` 입력 → Create new tag
4. 제목 `v1.1 성능 확인용`, 본문에 CHANGELOG 의 해당 부분 붙여넣기
5. 빌드된 파일(Nucleo `.bin`, Uno `.hex`, Zybo `BOOT.BIN` 등)이 필요하면 zip 으로 첨부
6. **Publish release** → 단톡방에 Release 링크 공유

팀원은 Release 페이지에서 **Source code (zip)** 를 받으면 그 버전 코드 전체가 나옵니다.

---

## 6. 자주 하는 질문

- **예전 버전 코드를 보고 싶어요** → 저장소 첫 화면 브랜치 선택 버튼 → Tags → `v1.0`
- **누가 언제 이 줄을 바꿨나요?** → 파일 열기 → **Blame**
- **내가 고친 걸 되돌리고 싶어요 (아직 커밋 전)** → GitHub Desktop 에서 파일 우클릭 → Discard changes
- **Git 을 안 쓰고 파일만 올리고 싶어요** → 저장소에서 Add file → Upload files 도 되지만, main 에 바로 들어가니 **로그·문서만** 이 방법을 쓰고 코드는 4장 방법으로
