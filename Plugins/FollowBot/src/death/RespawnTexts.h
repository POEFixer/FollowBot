// RespawnTexts.h - what the game writes on the death screen, in every client language
// (ClientStrings and ClientStrings2, unpack 24.12.2026). The texts are the only mark that
// tells where the one respawn button leads and which question a window asks, and the host
// hands plugins only a few of the game's texts, none of these. A text that is not listed (a
// patch changed it, another language) is unknown: the bot then takes no risk with it.
// Compare the lists with the unpack after a patch. No SDK: tests/test_death.cpp.
#pragma once

#include "../common/Strings.h"

#include <string>
#include <string_view>

namespace fb::death {

// The respawn button keeps you in the area.
inline constexpr const char* kRespawnHere[] = {
    "Resurrect at Checkpoint",
    "Revive at Checkpoint",
    "Resurrect",
    "Ressusciter à l'entrée",
    "Ressusciter",
    "Zum Kontrollpunkt",
    "Am Kontrollpunkt wiederbeleben",
    "Wiederauferstehen",
    "チェックポイントで復活する",
    "復活する",
    "체크포인트에서 부활",
    "부활",
    "Reviver no Ponto de Controle",
    "Reviver",
    "К контрольной точке",
    "Возрождение в контрольной точке",
    "Воскреснуть",
    "Resucitar en el punto de control",
    "Revivir en el punto de control",
    "Resucitar",
    "คืนชีพที่เช็คพอยน์",
    "คืนชีพ",
    "在記錄點重生",
    "重生",
    "Ara Noktada Diril",
    "Diril",
};

// It leads to town or the hideout.
inline constexpr const char* kRespawnElsewhere[] = {
    "Resurrect in Town",
    "Resurrect in Hideout",
    "Ressusciter en ville",
    "Ressusciter au Repaire",
    "Zur Stadt",
    "Im Versteck wiederbeleben",
    "街で復活する",
    "隠れ家で復活",
    "마을에서 부활",
    "은신처에서 부활",
    "Reviver na Vila",
    "Reviver no Refúgio",
    "Воскреснуть в лагере",
    "Возродиться в убежище",
    "Resucitar en el pueblo",
    "Resucitar en la guarida",
    "คืนชีพในเมือง",
    "คืนชีพในที่ซ่อน",
    "在城鎮重生",
    "在藏身處復活",
    "Kasabada Diril",
    "Sığınakta Diril",
};

// No respawn yet: party members can still revive you, or the map owner respawns the party.
inline constexpr const char* kWaitForParty[] = {
    "Wait for Party Members to Revive you",
    "Attendez que des membres du groupe vous ressuscitent",
    "Warte, dass Gruppenmitglieder dich wiederbeleben",
    "パーティーメンバーがあなたを復活させるのを待つ",
    "파티원이 부활시켜 주기를 기다리십시오",
    "Aguarde os membros do grupo te reviverem",
    "Дождитесь, пока член группы не воскресит вас",
    "Espera a que los miembros del grupo te revivan",
    "รอรับการคืนชีพจากสมาชิกปาร์ตี้",
    "等待隊伍成員復甦你",
    "Parti üyelerinin seni diriltmesini bekle",
    "Wait for the Map Owner to respawn the party",
    "Attendez que le propriétaire de la Carte ressuscite le groupe",
    "Warte, bis der Kartenbesitzer die Gruppe wiederbelebt",
    "マップ所有者がパーティーを復活させるのを待つ",
    "지도 소유자가 파티를 재소환하기를 기다리십시오",
    "Aguarde o dono do mapa reviver o grupo",
    "Дождитесь, пока владелец карты не возродит группу",
    "Espera a que el dueño del mapa resucite al grupo",
    "รอรับการคืนชีพของปาร์ตี้จากเจ้าของแผนที่",
    "等待地圖擁有者復活隊伍",
    "Harita sahibinin partiyi yeniden canlandırmasını bekle",
};

// The notice about respawning after a map boss was started.
inline constexpr const char* kBossNotice[] = {
    "Resurrecting after beginning a Map Boss encounter will remove all other encounters and monsters from the Area",
    "Ressusciter après avoir commencé une rencontre de Boss de Carte entraînera la suppression de toutes les autres rencontres et de tous les monstres de la Zone.",
    "Die Wiederbelebung nach dem Beginn einer Kartenboss-Begegnung entfernt alle anderen Begegnungen und Monster aus dem Gebiet.",
    "マップボスとの戦闘開始後に復活すると、そのエリアから他のすべてのエンカウンターとモンスターが削除されます。",
    "지도 보스 전투를 시작한 후 부활하면 해당 지역의 다른 모든 전투와 몬스터가 제거됩니다.",
    "Ressuscitar após iniciar um encontro com o Chefe do Mapa removerá todos os outros encontros e monstros da área",
    "Возрождение после начала сражения с боссом карты удалит весь остальной контент и монстров из области",
    "Si resucitas tras iniciar un encuentro con un jefe de mapa, todos los demás encuentros y monstruos del área se eliminarán",
    "การคืนชีพหลังจากที่เริ่มการเผชิญหน้าบอสประจำแผนที่จะกำจัดการเผชิญหน้าอื่นๆ และมอนสเตอร์ทั้งหมดออกจากด่านนี้",
    "在開始地圖頭目遭遇之後復活，會移除區域內所有其他遭遇和怪物",
    "Bir harita bossu karşılaşmasını başlattıktan sonra dirilmek, bölgedeki diğer tüm karşılaşmaları ve canavarları kaldırır",
};

// The question before a respawn that leaves the area.
inline constexpr const char* kLeaveAreaQuestions[] = {
    "This action will respawn you in a new area. Your party can join you when they are ready, or you can choose to wait for them to revive you. Proceed?",
    "If you leave this Area, you will not be able to return. Proceed?",
    "Cette action vous ressuscitera dans une nouvelle zone. Votre groupe peut vous rejoindre lorsque ses membres sont prêts, ou vous pouvez choisir d'attendre qu'ils vous ressuscitent. Êtes-vous sûr de vouloir continuer ?",
    "Si vous quittez cette Zone, vous ne pourrez pas y retourner. Quitter quand même ?",
    "Durch diese Aktion wirst du in einem neuen Gebiet wiederbelebt. Deine Gruppe kann sich dir anschließen, wenn sie bereit ist, oder du kannst warten, bis sie dich wiederbelebt. Fortfahren?",
    "Wenn du dieses Gebiet verlässt, wirst du nicht mehr zurückkehren können. Trotzdem fortfahren?",
    "このアクションは、あなたを新しいエリアにリスポーンさせます。パーティーの準備完了後にあなたに合流、またはパーティーがあなたを復活させるのを待つこともできます。続行しますか？",
    "このエリアを離れると戻ることができなくなります。続行しますか?",
    "계속하면 새로운 지역에서 재소환됩니다. 파티가 준비되면 합류할 수 있으며, 파티가 부활시켜 주기를 기다릴 수도 있습니다. 계속하시겠습니까?",
    "이 지역에서 나가면 돌아올 수 없습니다. 그래도 나가시겠습니까?",
    "Isso fará você renascer em outra área. Seu grupo pode se juntar a você depois ou você pode esperar que te revivam. Continuar?",
    "Se você sair desta área, não poderá retornar. Continuar?",
    "Вы возродитесь в новой области. Ваша группа сможет присоединиться к вам, когда будет готова; либо вы можете дождаться, пока вас воскресят. Продолжить?",
    "Покинув эту область, вы не сможете вернуться. Продолжить?",
    "Esta acción te hará resucitar en una nueva área. Los miembros de tu grupo podrán unirse a ti cuando estén listos, o puedes esperar a que te resuciten. ¿Quieres proceder?",
    "Si sales de esta área, no podrás regresar. ¿Quieres proceder?",
    "การกระทำนี้จะทำให้คุณคืนชีพในด่านใหม่ สมาชิกของคุณจะมาร่วมกับคุณได้หากพวกเขาพร้อม หรือคุณจะเลือกรอให้พวกเขาทำการคืนชีพให้กับคุณก็ได้ ดำเนินการต่อหรือไม่?",
    "หากคุณออกจากด่านนี้ คุณจะไม่สามารถกลับเข้ามาได้อีก ดำเนินการต่อหรือไม่?",
    "此行動會使你在一個新區域重生。你的隊伍可在準備就緒時加入你，或你可選擇等待他們復活你。是否繼續？",
    "如果你離開此區域，你將無法返回。要繼續嗎？",
    "Bu işlem seni yeni bir bölgede yeniden canlandıracak. Partin hazır olduğunda sana katılabilir veya onların seni diriltmesini beklemeyi seçebilirsin. Devam edilsin mi?",
    "Bu bölgeden ayrılırsan geri dönemezsin. Devam edilsin mi?",
};

// Letter case, line breaks and the game's size markup ("<size:28>{text}") do not matter.
inline std::string NormalText(std::string_view s) {
    const size_t open = s.find('{');
    if (!s.empty() && s.front() == '<' && open != std::string_view::npos && s.back() == '}' && s[open - 1] == '>')
        s = s.substr(open + 1, s.size() - open - 2);
    std::string out;
    bool gap = false;
    for (const char c : FoldCase(s)) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            gap = !out.empty();
            continue;
        }
        if (gap) out += ' ';
        gap = false;
        out += c;
    }
    return out;
}

template <size_t N>
bool IsOneOf(const std::string& shown, const char* const (&texts)[N]) {
    const std::string s = NormalText(shown);
    if (s.empty()) return false;
    for (const char* t : texts)
        if (s == NormalText(t)) return true;
    return false;
}

}  // namespace fb::death
