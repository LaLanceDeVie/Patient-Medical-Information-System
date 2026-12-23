#pragma once

#include <string>
#include <vector>

using RunnableFunction = void();

class Node {
private:
    Node* parentNode = nullptr;
    std::vector<Node*> children;
    bool isLeaf = false;
    int noOfChildNodes = 0;
    std::string helpMessage;
    RunnableFunction* methodToCall = nullptr;
    std::string nodeContent;

    void setChildrensParent(std::vector<Node*> children);
    void setChildren(std::vector<Node*> children);

public:
    Node(std::string nodeContent, std::vector<Node*> children);
    Node(std::string nodeContent, std::string helpMessage, std::vector<Node*> children);
    Node(std::string nodeContent, RunnableFunction* methodToCall, std::string helpMessage);
    ~Node();

    std::string getHelpMessage();
    std::string getNodeContent();
    int getNoOfChildNodes();
    bool isLeafNode();
    Node* getParentNode();
    void setParentNode(Node* parentNode);
    std::vector<Node*> getChildren();
    Node* getRootNode();
    void executeMethodToCall();
};

class Menu {
private:
    bool shouldAbortMenu = false;

protected:
    Node* currentNode = nullptr;
    std::string exitOptionName;
    std::string exitOptionHelpMessage;

    virtual bool entryCheckMethod() = 0;
    virtual void exitMethod() = 0;

    void printHelp();
    Menu(std::string exitOptionName, std::string exitOptionHelpMessage);
    virtual ~Menu();

    void continueWait();
    void abortMenu();
    void printDecorated(std::string str);

public:
    void display();
};
