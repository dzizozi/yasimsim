# YaSimsim public shortcut (one file for every user, no address or secret inside).
#  - Run WITH text input (from the setup page link shortcuts://run-shortcut?name=YaSimsim&input=text&text=<unlock url>):
#    stores the unlock link in a Reminder titled "YaSimsim" (Reminders sync to the Apple Watch; iCloud files do not).
#  - Run WITHOUT input (Action button on the watch): reads the newest "YaSimsim" reminder and POSTs to the link.
# Build on a Mac:  python3 make_shortcut.py && shortcuts sign --mode anyone --input YaSimsim-unsigned.shortcut --output YaSimsim.shortcut
import plistlib, uuid
U = lambda: str(uuid.uuid4()).upper()
G, F2, P, D = U(), U(), U(), U()

def tok(att):
    return {"Value": {"string": "\ufffc", "attachmentsByRange": {"{0, 1}": att}}, "WFSerializationType": "WFTextTokenString"}
def text(s):
    return {"Value": {"string": s, "attachmentsByRange": {}}, "WFSerializationType": "WFTextTokenString"}
def out(uid, name):
    return {"Type": "ActionOutput", "OutputUUID": uid, "OutputName": name}

actions = [
    {"WFWorkflowActionIdentifier": "is.workflow.actions.conditional", "WFWorkflowActionParameters": {
        "GroupingIdentifier": G, "WFControlFlowMode": 0, "WFCondition": 100,
        "WFInput": {"Type": "Variable", "Variable": {"Value": {"Type": "ExtensionInput"}, "WFSerializationType": "WFTextTokenAttachment"}}}},
    # --- activation (iPhone, from the setup page)
    {"WFWorkflowActionIdentifier": "is.workflow.actions.addnewreminder", "WFWorkflowActionParameters": {
        "WFCalendarItemTitle": "YaSimsim", "WFCalendarItemNotes": tok({"Type": "ExtensionInput"})}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.notification", "WFWorkflowActionParameters": {
        "WFNotificationActionTitle": "YaSimsim", "WFNotificationActionBody": text("\u2713 Apple Watch")}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.conditional", "WFWorkflowActionParameters": {
        "GroupingIdentifier": G, "WFControlFlowMode": 1}},
    # --- unlock (watch Action button)
    {"WFWorkflowActionIdentifier": "is.workflow.actions.filter.reminders", "WFWorkflowActionParameters": {
        "UUID": F2,
        "WFContentItemFilter": {"Value": {"WFActionParameterFilterPrefix": 1, "WFContentPredicateBoundedDate": False,
            "WFActionParameterFilterTemplates": [{"Operator": 4, "Property": "Title", "Removable": True,
                                                   "Values": {"String": "YaSimsim", "Unit": 4}}]},
            "WFSerializationType": "WFContentPredicateTableTemplate"},
        "WFContentItemSortProperty": "Creation Date", "WFContentItemSortOrder": "Latest First",
        "WFContentItemLimitEnabled": True, "WFContentItemLimitNumber": 1}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.properties.reminders", "WFWorkflowActionParameters": {
        "UUID": P, "WFContentItemPropertyName": "Notes",
        "WFInput": {"Value": out(F2, "Reminders"), "WFSerializationType": "WFTextTokenAttachment"}}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.downloadurl", "WFWorkflowActionParameters": {
        "UUID": D, "WFURL": tok(out(P, "Notes")), "WFHTTPMethod": "POST", "WFHTTPBodyType": "Form"}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.showresult", "WFWorkflowActionParameters": {
        "Text": tok(out(D, "Contents of URL"))}},
    {"WFWorkflowActionIdentifier": "is.workflow.actions.conditional", "WFWorkflowActionParameters": {
        "GroupingIdentifier": G, "WFControlFlowMode": 2}},
]
wf = {
    "WFWorkflowActions": actions,
    "WFWorkflowClientVersion": "2605.0.5",
    "WFWorkflowMinimumClientVersion": 900, "WFWorkflowMinimumClientVersionString": "900",
    "WFWorkflowIcon": {"WFWorkflowIconStartColor": 4282601983, "WFWorkflowIconGlyphNumber": 59511},
    "WFWorkflowImportQuestions": [],
    "WFWorkflowInputContentItemClasses": ["WFStringContentItem", "WFURLContentItem"],
    "WFWorkflowTypes": ["WatchKit"],
    "WFWorkflowHasShortcutInputVariables": True,
    "WFQuickActionSurfaces": [],
}
plistlib.dump(wf, open("YaSimsim-unsigned.shortcut", "wb"), fmt=plistlib.FMT_BINARY)
print("ok")
